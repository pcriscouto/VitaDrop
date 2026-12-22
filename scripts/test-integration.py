#!/usr/bin/env python3
"""Exercise the original receiver over TLS and optionally run the actual iOS client."""
import argparse
import hashlib
import hmac
import zipfile
import io
import http.client
import json
import os
import random
from pathlib import Path
import select
import socket
import ssl
import struct
import subprocess
import tempfile
import time
from urllib.parse import urlsplit, parse_qs

ROOT = Path(__file__).resolve().parents[1]
BLOCK = 4 * 1024 * 1024


def available_port():
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        return listener.getsockname()[1]


class Receiver:
    def __init__(self, directory, port):
        self.directory = directory
        self.port = port
        self.process = None
        self.qr = None
        self.fields = None
        self.token = None
        self.log = directory / "server.log"

    def start(self, ttl=None, mdns=None):
        with self.log.open("ab") as log:
            command = [str(ROOT / "build/host/vitadrop-host"), "--data", str(self.directory), "--port", str(self.port), "--auto-confirm"]
            if ttl is not None:
                command.extend(["--pair-ttl-ms", str(ttl)])
            if mdns is not None:
                command.extend(["--mdns-port", str(mdns)])
            self.process = subprocess.Popen(
                command,
                stdout=subprocess.PIPE, stderr=log, text=True,
            )
        if not select.select([self.process.stdout], [], [], 10)[0]:
            raise RuntimeError("Receiver startup timed out")
        line = self.process.stdout.readline().strip()
        if not line.startswith("PAIR "):
            raise RuntimeError(f"Receiver failed to start: {self.log.read_text()}")
        self.qr = line[5:]
        self.fields = {key: val[0] for key, val in parse_qs(urlsplit(self.qr).query).items()}
        assigned = int(self.fields["port"])
        assert 1 <= assigned <= 65535
        if self.port:
            assert assigned == self.port
        self.port = assigned

    def stop(self):
        if self.process and self.process.poll() is None:
            self.process.terminate()
            self.process.wait(timeout=10)
        if self.process and self.process.stdout:
            self.process.stdout.close()
        bad = self.log.read_text(errors="replace") if self.log.exists() else ""
        if "AddressSanitizer" in bad or "runtime error:" in bad:
            raise AssertionError(f"Receiver sanitizer detected an error: {bad[-3000:]}")

    def connect(self):
        # The QR contains the exact certificate digest observed through the pairing channel.
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        context.check_hostname = False
        context.verify_mode = ssl.CERT_NONE
        connection = http.client.HTTPSConnection("127.0.0.1", self.port, context=context, timeout=30)
        connection.connect()
        fingerprint = hashlib.sha256(connection.sock.getpeercert(binary_form=True)).hexdigest()
        if fingerprint != self.fields["fp"]:
            connection.close()
            raise AssertionError("Unexpected receiver certificate")
        return connection

    def request(self, method, path, expected=200, headers=None, body=None, auth=None):
        connection = self.connect()
        try:
            values = dict(headers or {})
            if auth is not None:
                values["Authorization"] = auth
            elif self.token:
                values["Authorization"] = f"Bearer {self.token}"
            connection.request(method, path, body=body, headers=values)
            response = connection.getresponse()
            length = response.getheader("Content-Length")
            assert length is not None and length.isdecimal(), ("Malformed Content-Length", length)
            raw = response.read()
            assert len(raw) == int(length), ("Truncated HTTP body",len(raw),length)
            content = json.loads(raw)
            assert response.status in (expected if isinstance(expected, tuple) else (expected,)), (method, path, response.status, expected, content)
            return content
        finally:
            connection.close()

    def pair(self):
        denied = self.request("POST", "/v1/pair", expected=403, auth="Pair " + "0" * 64)
        assert denied == {"error": "pairing_code_invalid"}
        self.token = self.request("POST", "/v1/pair", auth="Pair " + self.fields["secret"])["token"]
        self.request("POST", "/v1/pair", expected=403, auth="Pair " + self.fields["secret"])


def metadata(name, data, checksum=None):
    return {"X-File-Name": name.encode().hex(), "X-File-Size": str(len(data)),
            "X-File-SHA256": checksum or hashlib.sha256(data).hexdigest()}


def test_session(directory):
    receiver = Receiver(directory, 0)
    receiver.start()
    try:
        receiver.request("GET", "/v2/session", expected=403)
        receiver.pair()
        path = "/v2/transfers/" + "c" * 32
        # The X pressed to pair is the trust: no second confirmation is needed.
        assert receiver.request("GET", "/v2/session")["active"]
        receiver.request("GET", path, expected=404)
        assert receiver.request("POST", "/v2/session")["active"]
        folder = directory / "explorer" / "ux0" / "data"
        folder.mkdir(parents=True)
        for i in range(15):
            (folder / f"Folder{i:02}").mkdir()
        remote = lambda path: {"X-Remote-Path": path.encode().hex()}
        roots = receiver.request("GET", "/v2/directories", headers=remote("ux0:/data"))
        # The receiver's own state is out of reach, even for a trusted iPhone.
        for name in ("client.tokens", "trust.state", "core.armed", "core.ready", "core.retry", "core.rung", "core.log", "trash"):
            receiver.request("GET", "/v2/file", headers=remote("ux0:/data/VitaDrop/" + name), expected=403)
        assert len(roots["entries"]) == 12 and roots["more"]
        tail = receiver.request("GET", "/v2/directories", headers={**remote("ux0:/data"), "X-Offset": "12"})
        assert len(tail["entries"]) == 3 and not tail["more"]
        receiver.request("POST", "/v2/directories", headers=remote("ux0:/data/Jogos"))
        assert (folder / "Jogos").is_dir()
        receiver.request("POST", "/v2/directories", expected=403, headers=remote("ux0:/data/../escape"))
        receiver.request("GET", "/v2/directories", expected=403, headers=remote("ux0:/data/VitaDrop/state"))
        receiver.request("POST", "/v2/directories", expected=403, headers=remote("ur0:/data/Unsafe"))
        chosen = "/v2/transfers/" + "e" * 32
        data = b"folder fixture"
        receiver.request("PUT", chosen, headers={**metadata("test.bin", data), **remote("ux0:/data/Jogos")})
        receiver.request("PUT", chosen + "/data", headers={"X-Offset":"0"}, body=data)
        assert receiver.request("POST", chosen + "/finish")["complete"]
        assert (folder / "Jogos" / "test.bin").read_bytes() == data
        # A delivered file is sealed once; a same-size edit must break the seal and be detected.
        seal = directory / "state" / ("e" * 32 + ".verified")
        assert seal.exists() and receiver.request("GET", chosen)["complete"]
        (folder / "Jogos" / "test.bin").write_bytes(b"X" * len(data))
        receiver.request("GET", chosen, expected=409)
        (folder / "Jogos" / "test.bin").write_bytes(data)
        assert receiver.request("GET", chosen)["complete"]
        # Large files are hashed once per version; a same-size edit is hashed again.
        big = folder / "Jogos" / "big.bin"
        big.write_bytes(os.urandom(2 * 1024 * 1024))
        first = receiver.request("GET", "/v2/file", headers=remote("ux0:/data/Jogos/big.bin"))
        assert first["sha256"] == hashlib.sha256(big.read_bytes()).hexdigest()
        assert len(list((directory / "state" / "hashes").glob("*.hash"))) >= 1
        assert receiver.request("GET", "/v2/file", headers=remote("ux0:/data/Jogos/big.bin"))["sha256"] == first["sha256"]
        time.sleep(0.01)
        big.write_bytes(os.urandom(2 * 1024 * 1024))
        again = receiver.request("GET", "/v2/file", headers=remote("ux0:/data/Jogos/big.bin"))
        assert again["sha256"] == hashlib.sha256(big.read_bytes()).hexdigest() != first["sha256"]
        big.unlink()
        # Bytes are hashed on arrival, so finish needs no reread. Missing or damaged
        # running state falls back to a full verification of the partial file.
        for letter, damage in (("7", None), ("8", "delete"), ("9", "corrupt")):
            ident = letter * 32
            path = "/v2/transfers/" + ident
            payload = os.urandom(300_000)
            receiver.request("PUT", path, headers={**metadata(f"run-{letter}.bin", payload), **remote("ux0:/data/Jogos")})
            receiver.request("PUT", path + "/data", headers={"X-Offset": "0"}, body=payload[:120_000])
            receiver.request("PUT", path + "/data", headers={"X-Offset": "120000"}, body=payload[120_000:])
            running = directory / "state" / (ident + ".sha")
            assert running.exists()
            if damage == "delete":
                running.unlink()
            elif damage == "corrupt":
                running.write_bytes(running.read_bytes()[:-1] + b"\0")
            assert receiver.request("POST", path + "/finish")["complete"]
            assert (folder / "Jogos" / f"run-{letter}.bin").read_bytes() == payload
            assert not running.exists()
        bad = "/v2/transfers/" + "b" * 32
        payload = os.urandom(50_000)
        receiver.request("PUT", bad, headers={**metadata("run-bad.bin", payload, hashlib.sha256(b"x").hexdigest()),
                                              **remote("ux0:/data/Jogos")})
        receiver.request("PUT", bad + "/data", headers={"X-Offset": "0"}, body=payload)
        receiver.request("POST", bad + "/finish", expected=422)
        identical = "/v2/transfers/" + "f" * 32
        assert receiver.request("PUT", identical, headers={**metadata("test.bin", data), **remote("ux0:/data/Jogos")})["complete"]
        receiver.request("PUT", "/v2/transfers/"+"1"*32, expected=409,
                         headers={**metadata("test.bin", b"different"), **remote("ux0:/data/Jogos")})
        source_path = "ux0:/data/Jogos/test.bin"
        target_path = "ux0:/data/Jogos/copied.bin"
        original = receiver.request("GET", "/v2/file", headers=remote(source_path))
        assert original["sha256"] == hashlib.sha256(data).hexdigest()
        copy = {**remote(source_path), "X-Target-Path": target_path.encode().hex(),
                "X-Operation": "copy", "X-Operation-ID": "2"*32, "X-File-SHA256": original["sha256"]}
        assert receiver.request("POST", "/v2/mutations", headers=copy)["complete"]
        assert (folder/"Jogos"/"copied.bin").read_bytes() == data
        assert receiver.request("POST", "/v2/mutations", headers=copy)["complete"]
        move = {**remote(target_path), "X-Target-Path": "ux0:/data/Jogos/moved.bin".encode().hex(),
                "X-Operation": "move", "X-Operation-ID": "3"*32, "X-File-SHA256": original["sha256"]}
        assert receiver.request("POST", "/v2/mutations", headers=move)["complete"]
        assert not (folder/"Jogos"/"copied.bin").exists()
        assert (folder/"Jogos"/"moved.bin").read_bytes() == data
        delete = {**remote("ux0:/data/Jogos/moved.bin"), "X-Operation": "delete",
                  "X-Operation-ID": "4"*32, "X-File-SHA256": original["sha256"]}
        assert receiver.request("POST", "/v2/mutations", headers=delete)["complete"]
        assert not (folder/"Jogos"/"moved.bin").exists()
        (folder/"Jogos"/"moved.bin").write_bytes(data)
        assert receiver.request("POST", "/v2/mutations", headers=delete)["complete"]
        assert (folder/"Jogos"/"moved.bin").read_bytes() == data
        version = b"updated destination"
        replacement_id = "5"*32
        replacement = "/v2/transfers/" + replacement_id
        replacement_headers = {**metadata("test.bin", version), **remote("ux0:/data/Jogos"),
                               "X-Replace-SHA256": original["sha256"]}
        receiver.request("PUT", replacement, headers=replacement_headers)
        receiver.request("PUT", replacement+"/data", headers={"X-Offset":"0"}, body=version)
        # Simulate loss of power after the old file is preserved and before publishing.
        (folder/"Jogos"/"test.bin").rename(folder/"Jogos"/f".vitadrop-{replacement_id}.backup")
        assert receiver.request("GET", replacement)["offset"] == len(version)
        assert receiver.request("POST", replacement+"/finish")["complete"]
        assert (folder/"Jogos"/"test.bin").read_bytes() == version
        assert not (folder/"Jogos"/f".vitadrop-{replacement_id}.backup").exists()
        for letter in ("c", "d"):
            path = "/v2/transfers/" + letter * 32
            receiver.request("PUT", path, headers=metadata(letter + ".bin", b"sample"))
            receiver.request("PUT", path + "/data", headers={"X-Offset": "0"}, body=b"sample")
            assert receiver.request("POST", path + "/finish")["complete"]
        assert not receiver.request("DELETE", "/v2/session")["active"]
        receiver.request("GET", path, expected=403)
        assert receiver.request("POST", "/v2/session")["active"]
        receiver.stop()
        receiver.start()
        # Trust survives a restart of the receiver.
        assert receiver.request("GET", "/v2/session")["active"]
        assert receiver.request("GET", path)["complete"]
        # So does a revocation, until someone presses X again.
        assert not receiver.request("DELETE", "/v2/session")["active"]
        receiver.stop()
        receiver.start()
        assert not receiver.request("GET", "/v2/session")["active"]
        receiver.request("GET", path, expected=403)
        assert receiver.request("POST", "/v2/session")["active"]
        assert receiver.request("GET", path)["complete"]
        print("PASS host: persistent trust, automatic delivery, revocation and restart", flush=True)
    finally:
        receiver.stop()


def test_host(directory):
    receiver = Receiver(directory, available_port())
    (directory / "identity.new").write_bytes(b"incomplete identity")
    receiver.start(ttl=100)
    try:
        fingerprint = receiver.fields["fp"]
        time.sleep(0.2)
        receiver.request("POST", "/v1/pair", expected=403, auth="Pair " + receiver.fields["secret"])
        receiver.stop()
        receiver.start()
        assert receiver.fields["fp"] == fingerprint
        root = "/v1/transfers/" + "a" * 32
        assert receiver.request("GET", root, expected=403) == {"error": "pairing_required"}
        receiver.pair()
        data = bytes(range(256)) * (2 * BLOCK // 256)
        receiver.request("PUT", root, expected=400, headers=metadata("../escape", data))
        initial = receiver.request("PUT", root, headers=metadata("resume.bin", data))
        assert initial == {"offset": 0, "size": len(data), "block_max": 32 * 1024 * 1024, "complete": False}
        receiver.request("PUT", root + "/data", expected=409, headers={"X-Offset": "1"}, body=b"x")
        receiver.request("PUT", root + "/data", expected=413, headers={"X-Offset": "0", "Content-Length": str(32 * 1024 * 1024 + 1)})
        first = receiver.request("PUT", root + "/data", headers={"X-Offset": "0"}, body=data[:BLOCK])
        assert first["offset"] == BLOCK
        # TCP closes mid-block. The partially written bytes must not become a confirmed offset.
        connection = receiver.connect()
        connection.putrequest("PUT", root + "/data")
        connection.putheader("Authorization", f"Bearer {receiver.token}")
        connection.putheader("Content-Length", str(BLOCK))
        connection.putheader("X-Offset", str(BLOCK))
        connection.endheaders()
        connection.send(data[BLOCK:BLOCK+65536])
        connection.close()
        assert receiver.request("GET", root)["offset"] == BLOCK
        fingerprint = receiver.fields["fp"]
        receiver.stop()
        # Simulate a torn checkpoint write after the persisted first block.
        journal = directory / "state" / ("a" * 32 + ".journal")
        with journal.open("ab") as file:
            file.write(b"0000000")
        token_journal = directory / "client.tokens"
        with token_journal.open("ab") as file:
            file.write(b"incomplete-token")
        receiver.start()
        assert token_journal.stat().st_size == 65
        assert receiver.fields["fp"] == fingerprint
        assert receiver.request("GET", root)["offset"] == BLOCK
        assert journal.stat().st_size == 33
        receiver.request("PUT", root, expected=409, headers=metadata("changed.bin", data))
        receiver.request("POST", root + "/finish", expected=409)
        receiver.request("PUT", root + "/data", headers={"X-Offset": str(BLOCK)}, body=data[BLOCK:])
        assert receiver.request("POST", root + "/finish")["complete"]
        assert receiver.request("POST", root + "/finish")["complete"]
        receiver.request("DELETE", root, expected=409)
        delivered = directory / "received" / ("a" * 32 + "-resume.bin")
        assert delivered.read_bytes() == data
        bad = "/v1/transfers/" + "b" * 32
        receiver.request("PUT", bad, headers=metadata("bad.bin", b"bad", "0" * 64))
        receiver.request("PUT", bad + "/data", headers={"X-Offset": "0"}, body=b"bad")
        receiver.request("POST", bad + "/finish", expected=422)
        assert not (directory / "received" / ("b" * 32 + "-bad.bin")).exists()
        receiver.request("DELETE", bad)
        receiver.request("GET", bad, expected=404)
        # An inconsistent partial remains explicitly discardable without touching deliveries.
        corrupt = "/v1/transfers/" + "c" * 32
        receiver.request("PUT", corrupt, headers=metadata("corrupt.bin", b"abc"))
        receiver.request("PUT", corrupt + "/data", headers={"X-Offset": "0"}, body=b"abc")
        (directory / "state" / ("c" * 32 + ".part")).write_bytes(b"a")
        receiver.request("GET", corrupt, expected=500)
        receiver.request("DELETE", corrupt)
        receiver.request("GET", corrupt, expected=404)
        collision = "/v1/transfers/" + "d" * 32
        receiver.request("PUT", collision, headers=metadata("collision.bin", b"abc"))
        receiver.request("PUT", collision + "/data", headers={"X-Offset": "0"}, body=b"abc")
        existing = directory / "received" / ("d" * 32 + "-collision.bin")
        existing.write_bytes(b"already here")
        receiver.request("POST", collision + "/finish", expected=409)
        receiver.request("DELETE", collision)
        assert existing.read_bytes() == b"already here"
        # A physically confirmed new pairing invalidates the previous credential.
        old_token = receiver.token
        receiver.pair()
        receiver.request("GET", root, expected=403, auth="Bearer " + old_token)
        assert receiver.request("GET", root)["complete"] and delivered.read_bytes() == data
        print("PASS host: authentication, expired/used secret, bounds, SHA-256, partial write, restart, torn journal, idempotent finish and deletion", flush=True)
    finally:
        receiver.stop()


def hash_file(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def test_ios(directory, simulator, size):
    (directory / "explorer" / "ux0" / "data").mkdir(parents=True)
    receiver = Receiver(directory, available_port())
    receiver.start()
    log = ROOT / "build/ios-integration.log"
    try:
        env = dict(os.environ, TEST_RUNNER_VITADROP_TEST_QR=receiver.qr,
                   TEST_RUNNER_VITADROP_TEST_SIZE=str(size), TEST_RUNNER_VITADROP_TEST_RESTART="1")
        command = ["xcodebuild", "-project", str(ROOT / "ios/VitaDrop.xcodeproj"), "-scheme", "VitaDrop",
                   "-destination", f"id={simulator}", "-derivedDataPath", str(ROOT / "build/ios"),
                   "-parallel-testing-enabled", "NO", "test"]
        checkpoint = directory / "state" / "0123456789abcdef0123456789abcdef.journal"
        restarted = False
        with log.open("w") as stream:
            process = subprocess.Popen(command, env=env, stdout=stream, stderr=subprocess.STDOUT)
            deadline = time.monotonic() + 900
            try:
                while process.poll() is None:
                    if time.monotonic() > deadline:
                        raise TimeoutError("iOS integration timed out")
                    if not restarted and checkpoint.exists() and checkpoint.stat().st_size >= 33:
                        # Let the first block response reach the actual client, then force a real offline window.
                        time.sleep(0.4)
                        fingerprint = receiver.fields["fp"]
                        receiver.stop()
                        time.sleep(3)
                        receiver.start()
                        assert receiver.fields["fp"] == fingerprint
                        restarted = True
                    time.sleep(0.05)
                if process.returncode:
                    raise subprocess.CalledProcessError(process.returncode, command)
                assert restarted, "Receiver restart was not exercised by the iOS test"
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.wait(timeout=20)
        delivered = directory / "received" / "0123456789abcdef0123456789abcdef-integration.bin"
        assert delivered.stat().st_size == size, "Swift integration did not deliver the file"
        expected = hashlib.sha256()
        block = bytes(range(256)) * 4096
        remaining = size
        while remaining:
            count = min(len(block), remaining)
            expected.update(block[:count])
            remaining -= count
        assert hash_file(delivered) == expected.hexdigest()
        print(f"PASS iOS: {size} bytes, resumed after receiver restart at {BLOCK}, SHA-256 independently verified, certificate mismatch rejected", flush=True)
    finally:
        receiver.stop()


def test_ios_ui(directory, simulator):
    receiver = Receiver(directory, available_port())
    record_id = "d6cc433c3a6e4e09bc8eabd731650f01"
    filename = "VitaDrop-teste.bin"
    fixture = (bytes(range(256)) * 32768)
    checksum = hashlib.sha256(fixture).hexdigest()
    command = ["xcodebuild", "-project", str(ROOT / "ios/VitaDrop.xcodeproj"),
               "-scheme", "VitaDropHardware", "-configuration", "Release",
               "-destination", f"id={simulator}", "-derivedDataPath", str(ROOT / "build/ios-ui"),
               "-parallel-testing-enabled", "NO"]
    log = ROOT / "build/ios-ui-transfer.log"
    def transfer_folder():
        container = Path(subprocess.check_output(["xcrun", "simctl", "get_app_container", simulator,
                                                 "com.pedrocouto.vitadrop", "data"], text=True).strip())
        return container / "Library/Application Support/VitaDrop"

    with log.open("w") as stream:
        subprocess.run(command + ["build-for-testing"], check=True, stdout=stream, stderr=subprocess.STDOUT)
        subprocess.run(["xcrun", "simctl", "install", simulator,
                        str(ROOT / "build/ios-ui/Build/Products/Release-iphonesimulator/VitaDrop.app")], check=True)
        folder = transfer_folder()
        folder.mkdir(parents=True, exist_ok=True)
        record = folder / "transfer.json"
        source = folder / (record_id + ".source")
        if record.exists() or source.exists():
            raise RuntimeError("The UI test requires a simulator with no existing transfer.")
        source.write_bytes(fixture)
        record.write_text(json.dumps({"id": record_id, "name": filename, "size": len(fixture),
                                      "sha256": checksum, "localName": source.name, "complete": False}))
        try:
            receiver.start()
            env = dict(os.environ, TEST_RUNNER_VITADROP_UI_TEST_QR=receiver.qr)
            subprocess.run(command + ["-only-testing:VitaDropUITests/HardwareTransferUITests/testSimulatorTransfer",
                                      "test-without-building"], check=True, env=env, stdout=stream,
                           stderr=subprocess.STDOUT, timeout=300)
            delivered = directory / "received" / (record_id + "-" + filename)
            assert delivered.stat().st_size == len(fixture) and hash_file(delivered) == checksum
            assert json.loads((transfer_folder() / "transfer.json").read_text())["complete"] is True
            print("PASS iOS UI: pairing, send action, verified delivery and independent SHA-256", flush=True)
        finally:
            receiver.stop()
            subprocess.run(["xcrun", "simctl", "terminate", simulator, "com.pedrocouto.vitadrop"],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            for location in {folder, transfer_folder()}:
                record = location / "transfer.json"
                source = location / (record_id + ".source")
                if record.exists() and json.loads(record.read_text()).get("id") == record_id:
                    record.unlink()
                if source.exists() and hash_file(source) == checksum:
                    source.unlink()


def test_trash(directory):
    receiver = Receiver(directory, 0)
    receiver.start()
    try:
        receiver.pair()
        root = directory / "explorer" / "ux0"
        games = root / "data" / "Jogos" / "Aventura"
        (games / "deep" / "er").mkdir(parents=True)
        (games / "a.bin").write_bytes(b"a" * 1000)
        (games / "deep" / "er" / "b.bin").write_bytes(b"b")
        (root / "data" / "nota.txt").write_bytes(b"nota")
        encoded = lambda path: path.encode().hex()
        def put(path, ident, expected=200):
            return receiver.request("POST", "/v2/trash", headers={"X-Remote-Path": encoded(path), "X-Operation-ID": ident}, expected=expected)
        def listed(target=receiver):
            items, skip = [], 0
            while True:
                page = target.request("GET", "/v2/trash", headers={"X-Offset": str(skip)})
                items += page["entries"]
                if not page["more"]:
                    return {bytes.fromhex(i["pathHex"]).decode(): i for i in items}
                skip = page["next"]
        ident = lambda n: f"{n:032x}"
        assert listed() == {}
        # A file, retried after a lost reply, then restored to the same place.
        put("ux0:/data/nota.txt", ident(1))
        put("ux0:/data/nota.txt", ident(1))
        assert not (root / "data" / "nota.txt").exists()
        item = listed()["ux0:/data/nota.txt"]
        assert item["size"] == 4 and item["days"] == 7 and not item["directory"]
        put("ux0:/data/other.txt", ident(1), expected=409)
        receiver.request("POST", "/v2/trash/" + ident(1))
        assert (root / "data" / "nota.txt").read_bytes() == b"nota" and listed() == {}
        receiver.request("POST", "/v2/trash/" + ident(1), expected=404)
        # A whole folder moves at once and comes back even if its parent is gone.
        put("ux0:/data/Jogos/Aventura", ident(2))
        (root / "data" / "Jogos").rmdir()
        receiver.stop(); receiver.start()
        assert listed()["ux0:/data/Jogos/Aventura"]["directory"]
        receiver.request("POST", "/v2/trash/" + ident(2))
        assert (games / "deep" / "er" / "b.bin").read_bytes() == b"b"
        # Never over something that took its place.
        put("ux0:/data/nota.txt", ident(3))
        (root / "data" / "nota.txt").write_bytes(b"nova")
        receiver.request("POST", "/v2/trash/" + ident(3), expected=409)
        assert (root / "data" / "nota.txt").read_bytes() == b"nova"
        # Roots, the receiver's own folders and the trash itself are off limits.
        (root / "app").mkdir()
        (root / "data" / "VitaDrop" / "received").mkdir()
        for path in ("ux0:/data", "ux0:/app", "ux0:/data/VitaDrop", "ux0:/data/VitaDrop/received", "ux0:/data/VitaDrop/trash", "ux0:/data/VitaDrop/state", "ux0:"):
            put(path, ident(4), expected=403)
        put("ux0:/data/nada", ident(4), expected=404)
        put("ux0:/data/nota.txt", "zz", expected=400)
        # Pages, one removal for good, then everything.
        for i in range(20):
            (root / "data" / f"t{i}.bin").write_bytes(b"x")
            put(f"ux0:/data/t{i}.bin", ident(100 + i))
        assert len(listed()) == 21
        receiver.request("DELETE", "/v2/trash/" + ident(100))
        assert len(listed()) == 20
        put("ux0:/data/Jogos/Aventura", ident(5))
        # Emptying stays inside the trash.
        outside = {p: p.read_bytes() for p in directory.rglob("*") if p.is_file() and "trash" not in str(p.relative_to(directory)) and p.suffix != ".log"}
        receiver.request("DELETE", "/v2/trash")
        assert all(p.read_bytes() == data for p, data in outside.items()) and outside
        assert listed() == {} and not list((root / "data" / "VitaDrop" / "trash").iterdir())
        # Seven days: age the notes on disk, as the clock would.
        now = int(time.time())
        for n, age in ((6, 8), (7, 5), (8, None)):
            (root / "data" / f"e{n}.bin").write_bytes(b"x")
            put(f"ux0:/data/e{n}.bin", ident(n))
            stamp = 0 if age is None else now - age * 86400
            (directory / "state" / ("trash-" + ident(n))).write_text(f"VDT1\n{stamp}\nux0:/data/e{n}.bin\n")
        receiver.stop(); receiver.start()
        left = listed()
        # The one with no valid date starts its seven days now.
        assert {k: v["days"] for k, v in left.items()} == {"ux0:/data/e7.bin": 2, "ux0:/data/e8.bin": 7}
        assert not (root / "data" / "VitaDrop" / "trash" / ident(6)).exists()
        print("PASS host: trash moves, restores, protects, pages and expires", flush=True)
    finally:
        receiver.stop()


def mdns_query(port, names):
    """Sends a legacy unicast DNS-SD query and returns the decoded records."""
    import struct
    def encode(name):
        return b"".join(bytes([len(p)]) + p.encode() for p in name.split(".")) + b"\0"
    def decode(packet, at):
        labels, jumped, end = [], False, None
        while True:
            n = packet[at]
            if n & 0xC0 == 0xC0:
                if not jumped:
                    end = at + 2
                at, jumped = ((n & 0x3F) << 8) | packet[at + 1], True
                continue
            at += 1
            if not n:
                break
            labels.append(packet[at:at + n].decode())
            at += n
        return ".".join(labels), (end if jumped else at)
    query = struct.pack(">HHHHHH", 0x1234, 0, len(names), 0, 0, 0)
    for name, kind in names:
        query += encode(name) + struct.pack(">HH", kind, 1)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
        udp.settimeout(3)
        udp.sendto(query, ("127.0.0.1", port))
        packet, _ = udp.recvfrom(1500)
    ident, flags, questions, answers = struct.unpack(">HHHH", packet[:8])
    assert ident == 0x1234 and flags & 0x8000 and questions == len(names)
    at = 12
    for _ in range(questions):
        _, at = decode(packet, at)
        at += 4
    records = {}
    for _ in range(answers):
        name, at = decode(packet, at)
        kind, klass, ttl, length = struct.unpack(">HHIH", packet[at:at + 10])
        at += 10
        data = packet[at:at + length]
        assert ttl <= 10 and klass == 1, "legacy answers use short TTLs and no cache-flush"
        if kind == 12:
            value = decode(packet, at)[0]
        elif kind == 33:
            value = (struct.unpack(">H", data[4:6])[0], decode(packet, at + 6)[0])
        elif kind == 16:
            value, i = [], 0
            while i < len(data):
                value.append(data[i + 1:i + 1 + data[i]].decode())
                i += 1 + data[i]
        elif kind == 1:
            value = socket.inet_ntoa(data)
        records[(name, kind)] = value
        at += length
    return records


def answers(port, service):
    try:
        return (service, 12) in mdns_query(port, [(service, 12)])
    except (socket.timeout, AssertionError):
        return False


def wait_for(condition, timeout=10):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if condition():
            return True
        time.sleep(0.1)
    return False


def port_open(port):
    with socket.socket() as probe:
        probe.settimeout(0.3)
        return probe.connect_ex(("127.0.0.1", port)) == 0


def sfo(**keys):
    names, values, entries = b"", b"", b""
    for key, text in sorted(keys.items()):
        data = text.encode() + b"\0"
        entries += struct.pack("<HBBIII", len(names), 4, 2, len(data), len(data), len(values))
        names += key.encode() + b"\0"
        values += data
    start = 20 + len(entries)
    return b"\0PSF" + struct.pack("<IIII", 0x101, start, start + len(names), len(keys)) + entries + names + values


SAFE, FULL = (b"SCE\0" + bytes(0x7C) + struct.pack("<Q", 0x2F00000000000000 + n) + bytes(4000) for n in (2, 1))


def vpk(files=(), title_id="ABCD12345", title="Meu app", eboot=SAFE, compression=zipfile.ZIP_DEFLATED):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", compression) as archive:
        archive.writestr("sce_sys/param.sfo", sfo(TITLE_ID=title_id, TITLE=title))
        archive.writestr("eboot.bin", eboot)
        for name, data in files:
            archive.writestr(name, data)
    return out.getvalue()


def test_install(directory):
    receiver = Receiver(directory, 0)
    folder = directory / "explorer" / "ux0" / "data"
    folder.mkdir(parents=True)
    apps = directory / "explorer" / "ux0" / "app"
    receiver.start()

    def install(data, expected=200, name="app.vpk", checksum=None):
        (folder / name).write_bytes(data)
        headers = {"X-Remote-Path": f"ux0:/data/{name}".encode().hex(),
                   "X-File-SHA256": checksum or hashlib.sha256(data).hexdigest()}
        answer = receiver.request("POST", "/v2/install", expected=expected, headers=headers)
        assert not (directory / "install").exists(), "something was left behind"
        return answer

    def refused(data):
        before = sorted(apps.rglob("*"))
        answer = install(data, expected=422)["error"]
        assert sorted(apps.rglob("*")) == before and sorted(folder.iterdir()) == [folder / "app.vpk"]
        return answer

    try:
        receiver.pair()
        big = os.urandom(700_000) + bytes(2_000_000)
        good = [("dados/", b""), ("dados/nivel 1/mapa.bin", big), ("vazio.txt", b""), ("dados/ação.txt", b"oi")]
        for compression in (zipfile.ZIP_DEFLATED, zipfile.ZIP_STORED):
            data = vpk(good, title='Jogo "bom"\n', compression=compression)
            answer = install(data)
            assert answer == {"title": "Jogo 'bom' ", "title_id": "ABCD12345", "replaced": compression == zipfile.ZIP_STORED}
        app = apps / "ABCD12345"
        assert (app / "dados/nivel 1/mapa.bin").read_bytes() == big and (app / "dados/ação.txt").read_bytes() == b"oi"
        assert (app / "vazio.txt").read_bytes() == b"" and (app / "eboot.bin").read_bytes() == SAFE
        head = (app / "sce_sys/package/head.bin").read_bytes()
        assert len(head) == 1072 and head[0x30:0x54] == b"EP9000-ABCD12345_00-0000000000000000"

        def digest(data):
            h = hashlib.sha1(data).digest()
            block = h[4:12] * 2 + h[12:16] + h[16:17] + h[1:4]
            return hashlib.sha1((block + block[16:24]).ljust(64, b"\0")).digest()[:16]

        at, size, header = (struct.unpack(">I", head[o:o + 4])[0] for o in (8, 16, 0xD0))
        out, total = (struct.unpack(">I", head[o:o + 4])[0] for o in (0xD4, 0xE8))
        assert head[total:total + 16] == digest(head[:total])
        assert head[out:out + 16] == digest(head[at:at + size - 64]) and head[header:header + 16] == digest(head[:header])
        # An update removes what the older version had and the newer has not.
        install(vpk([("novo.txt", b"2")]))
        assert (app / "novo.txt").exists() and not (app / "dados").exists()
        install(vpk(title_id="VITASHELL", eboot=FULL))
        # Paths that leave the folder, in every spelling.
        for name in ("../fora.txt", "a/../../fora.txt", "/etc/fora", "ux0:fora", "a\\..\\fora", "a//b", "./a", "a/.", "fim. ", "x" * 300):
            assert refused(vpk([(name, b"x")])) == "vpk_unsafe", name
        link = zipfile.ZipInfo("atalho")
        link.create_system, link.external_attr = 3, 0o120777 << 16
        assert refused(vpk([(link, b"/etc")])) == "vpk_unsafe"
        for title_id in ("NPXS10015", "PCSE00001", "NPXX00001", "VDROP0001"):
            assert refused(vpk(title_id=title_id)) == "vpk_protected"
        for title_id in ("abcd12345", "ABCD1234", "../../../x", "ABCD-1234", "NPXS10015 "):
            assert refused(vpk(title_id=title_id)) == "vpk_not_app"
        assert refused(vpk(eboot=b"MZ" + bytes(500))) == "vpk_not_app"
        assert refused(b"PK" + bytes(100)) == "vpk_damaged"
        assert refused(vpk([("a.txt", b"1"), ("A.TXT", b"2")])) == "vpk_damaged", "two files with one name"
        # Sizes that lie, in both directions, and a checksum that does not match.
        data = vpk([("isca.bin", bytes(300_000))])
        entry = data.rindex(b"isca.bin") - 46
        for offset, value in ((24, 1000), (24, 900_000), (24, 3_000_000_000), (16, 7), (42, 0x7FFFFFFF), (20, 5)):
            damaged = bytearray(data)
            struct.pack_into("<I", damaged, entry + offset, value)
            assert refused(bytes(damaged)) in ("vpk_damaged", "vpk_failed", "vpk_space"), offset
        encrypted = bytearray(data)
        encrypted[entry + 8] |= 1
        assert refused(bytes(encrypted)) == "vpk_unsupported"
        # Anything at all in the bytes: refused or installed, never a crash.
        noise = random.Random(3)
        small = vpk([("a/b.txt", b"conteudo" * 40)])
        for i in range(400):
            broken = bytearray(small)
            for _ in range(noise.randrange(1, 6)):
                broken[noise.randrange(len(broken) * (i % 2) // 2, len(broken))] = noise.randrange(256)
            (folder / "app.vpk").write_bytes(broken)
            receiver.request("POST", "/v2/install", expected=(200, 422), headers={
                "X-Remote-Path": b"ux0:/data/app.vpk".hex(), "X-File-SHA256": hashlib.sha256(broken).hexdigest()})
        assert {p.name for p in directory.iterdir()} <= {"explorer", "state", "received", "trash", "identity.bin", "client.tokens",
                                                         "trust.state", "server.log", "storage-probe.txt"}
        # Only the file the iPhone means, and only while it is trusted.
        install(good := vpk(), expected=409, checksum="0" * 64)
        install(good, expected=400, name="app.zip")
        receiver.request("GET", "/v2/install", expected=400)
        receiver.request("DELETE", "/v2/session")
        install(good, expected=403)
        print("PASS host: VPK installs, updates, and refuses escapes, protected titles and damage", flush=True)
    finally:
        receiver.stop()


def test_discovery(directory):
    # Bonjour: found by type, identified by fingerprint, resolved to the port.
    port = available_port()
    app = Receiver(directory, 0)
    app.start(mdns=port)
    try:
        service = "_vitadrop._tcp.local"
        records = mdns_query(port, [(service, 12)])
        instance = records[(service, 12)]
        assert instance.startswith("PS Vita (") and instance.endswith("._vitadrop._tcp.local")
        assert f"fp={app.fields['fp']}" in records[(instance, 16)]
        assert f"at=127.0.0.1:{app.port}" in records[(instance, 16)]
        srv_port, host = records[(instance, 33)]
        assert srv_port == app.port and records[(host, 1)] == "127.0.0.1"
        assert mdns_query(port, [(host, 1)])[(host, 1)] == "127.0.0.1"
        # Anyone on the network can send garbage to this port.
        noise = random.Random(7)
        valid = b"\0\1\0\0\0\1\0\0\0\0\0\0\x09_vitadrop\x04_tcp\x05local\0\0\x0c\0\1"
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
            for i in range(3000):
                packet = bytearray(valid + noise.randbytes(noise.randrange(40)) if i % 2 else noise.randbytes(noise.randrange(1500)))
                for _ in range(noise.randrange(6)):
                    if packet:
                        packet[noise.randrange(len(packet))] = noise.choice((0, 0x3F, 0xC0, 0xFF, noise.randrange(256)))
                udp.sendto(bytes(packet), ("127.0.0.1", port))
                if i % 50 == 0:
                    time.sleep(0.005)
        assert wait_for(lambda: answers(port, service)), "Bonjour stopped answering after malformed packets"
        print("PASS host: Bonjour discovery, malformed packets survived", flush=True)
    finally:
        app.stop()


def test_doorbell(directory):
    app = Receiver(directory, 0)
    app.start()
    app.pair()
    port = available_port()
    log = (directory / "bell.log").open("ab")
    bell = subprocess.Popen([str(ROOT / "build/host/vitadrop-host"), "--data", str(directory), "--doorbell", str(port)],
                            stdout=subprocess.PIPE, stderr=log, text=True)
    udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    udp.settimeout(1)
    udp.connect(("127.0.0.1", port))

    def ask(message):
        udp.send(message)
        try:
            return udp.recv(200)
        except socket.timeout:
            return None

    def proof(token, challenge):
        key = hashlib.sha256(token.encode()).hexdigest().encode()
        return b"VDRB1!" + hmac.new(key, b"VitaDrop doorbell" + challenge, hashlib.sha256).digest()

    def challenge():
        reply = ask(b"VDRB1?")
        assert len(reply) == 22 and reply[:6] == b"VDRB1N"
        return reply[6:]

    def opened():
        return bool(select.select([bell.stdout], [], [], 0.3)[0]) and bell.stdout.readline() == "OPEN\n"

    try:
        assert bell.stdout.readline().startswith("BELL ")
        assert ask(proof(app.token, bytes(16))) is None, "rang without a challenge"
        first = challenge()
        assert first != challenge(), "a challenge was repeated"
        assert ask(proof("0" * 64, challenge())) is None and not opened(), "a stranger rang"
        # A game is open: say so and leave it alone.
        (directory / "busy").touch()
        assert ask(proof(app.token, challenge())) == b"VDRB1=B" and not opened()
        (directory / "busy").unlink()
        good = proof(app.token, challenge())
        assert ask(good) == b"VDRB1=A" and opened(), "the trusted iPhone could not ring"
        assert ask(good) is None, "a recorded ring worked twice"
        # Ringing again while the app starts must not launch it twice.
        assert ask(proof(app.token, challenge())) == b"VDRB1=A" and not opened()
        noise = random.Random(11)
        for i in range(3000):
            udp.send((b"VDRB1" if i % 2 else b"") + noise.randbytes(noise.randrange(1, 1400)))
            if i % 50 == 0:
                time.sleep(0.005)
        udp.close()
        udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        udp.settimeout(1)
        udp.connect(("127.0.0.1", port))
        # Revoked on the Vita: the key is gone and so is the bell.
        app.request("DELETE", "/v2/session")
        assert ask(proof(app.token, challenge())) is None
        assert bell.poll() is None
        print("PASS host: doorbell opens the app once, only for the trusted iPhone", flush=True)
    finally:
        app.stop()
        udp.close()
        bell.terminate()
        bell.wait(timeout=10)
        bell.stdout.close()
        log.close()
        bad = (directory / "bell.log").read_text(errors="replace")
        if "AddressSanitizer" in bad or "runtime error:" in bad:
            raise AssertionError(f"Doorbell sanitizer detected an error: {bad[-3000:]}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--simulator", help="iOS simulator UUID, omit for host-only testing")
    parser.add_argument("--ui-simulator", help="Dedicated unpaired iOS simulator UUID for UI transfer test")
    parser.add_argument("--size", type=int, default=1024 * 1024 * 1024)
    args = parser.parse_args()
    if args.size <= BLOCK or args.size > 4294967295:
        parser.error("--size must exceed one block and fit in 4 GiB")
    with tempfile.TemporaryDirectory(prefix="vitadrop-autoport-", dir=ROOT / "build") as temporary:
        receiver=Receiver(Path(temporary),0)
        receiver.start()
        try:
            assert receiver.port > 0
            receiver.pair()
            receiver.request("GET","/v1/transfers/"+"0"*32,expected=404)
            print("PASS host: dynamically assigned port published in QR",flush=True)
        finally:
            receiver.stop()
    with tempfile.TemporaryDirectory(prefix="vitadrop-host-", dir=ROOT / "build") as temporary:
        test_host(Path(temporary))
    with tempfile.TemporaryDirectory(prefix="vitadrop-session-", dir=ROOT / "build") as temporary:
        test_session(Path(temporary))
    with tempfile.TemporaryDirectory(prefix="vitadrop-trash-", dir=ROOT / "build") as temporary:
        test_trash(Path(temporary))
    with tempfile.TemporaryDirectory(prefix="vitadrop-install-", dir=ROOT / "build") as temporary:
        test_install(Path(temporary))
    with tempfile.TemporaryDirectory(prefix="vitadrop-discovery-", dir=ROOT / "build") as temporary:
        test_discovery(Path(temporary))
    with tempfile.TemporaryDirectory(prefix="vitadrop-doorbell-", dir=ROOT / "build") as temporary:
        test_doorbell(Path(temporary))
    if args.simulator:
        with tempfile.TemporaryDirectory(prefix="vitadrop-ios-", dir=ROOT / "build") as temporary:
            test_ios(Path(temporary), args.simulator, args.size)
    if args.ui_simulator:
        with tempfile.TemporaryDirectory(prefix="vitadrop-ui-", dir=ROOT / "build") as temporary:
            test_ios_ui(Path(temporary), args.ui_simulator)


if __name__ == "__main__":
    main()
