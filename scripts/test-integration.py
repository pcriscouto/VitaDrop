#!/usr/bin/env python3
"""Exercise the original receiver over TLS and optionally run the actual iOS client."""
import argparse
import hashlib
import http.client
import json
import os
import random
from pathlib import Path
import select
import socket
import ssl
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

    def start(self, ttl=None):
        with self.log.open("ab") as log:
            command = [str(ROOT / "build/host/vitadrop-host"), "--data", str(self.directory), "--port", str(self.port), "--auto-confirm"]
            if ttl is not None:
                command.extend(["--pair-ttl-ms", str(ttl)])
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
            assert response.status == expected, (method, path, response.status, expected, content)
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
        for name in ("client.tokens", "trust.state", "core.pause", "core.busy", "core.yielded", "core.installed", "core.armed", "core.log", "trash"):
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


def test_core(directory):
    # Pair in the app first: the core never pairs, it relies on that X.
    app = Receiver(directory, available_port())
    app.start()
    try:
        app.pair()
        fingerprint, token, port = app.fields["fp"], app.token, app.port
    finally:
        app.stop()
    mdns_port = available_port()
    log = (directory / "core.log").open("ab")
    (directory / "core.armed").write_text("")
    core = subprocess.Popen([str(ROOT / "build/host/vitadrop-host"), "--data", str(directory),
                             "--port", str(port), "--mdns-port", str(mdns_port), "--core"],
                            stdout=subprocess.PIPE, stderr=log, text=True)
    try:
        assert core.stdout.readline().startswith("CORE ")
        assert wait_for(lambda: port_open(port)), "core did not start serving"
        client = Receiver(directory, port)
        client.fields, client.token = {"fp": fingerprint}, token
        # A start is spent until the core has run well for a while.
        armed = directory / "core.armed"
        assert not armed.exists(), "the next start was allowed before this one proved itself"
        # The paired iPhone is served at once, with no session confirmation.
        assert client.request("GET", "/v2/session")["active"]
        client.request("GET", "/v2/transfers/" + "e" * 32, expected=404)
        data = b"sent while the app is closed"
        path = "/v2/transfers/" + "e" * 32
        client.request("PUT", path, headers=metadata("background.txt", data))
        client.request("PUT", path + "/data", headers={"X-Offset": "0"}, body=data)
        assert client.request("POST", path + "/finish")["complete"]
        assert wait_for(armed.exists, 6), "a healthy core never earned its next start"
        # It cannot pair and cannot ask for X: there is no one to press it.
        assert client.request("POST", "/v1/pair", expected=403, auth="Pair " + "0" * 64) == {"error": "pair_in_app"}
        assert not client.request("DELETE", "/v2/session")["active"]
        # A revoked iPhone cannot fall back to the older protocol either.
        assert client.request("GET", "/v1/transfers/" + "e" * 32, expected=403) == {"error": "session_required"}
        assert client.request("DELETE", "/v1/transfers/" + "e" * 32, expected=403) == {"error": "session_required"}
        assert client.request("POST", "/v2/session", expected=403) == {"error": "confirmation_unavailable"}
        # Bonjour: found by type, identified by fingerprint, resolved to the port.
        service = "_vitadrop._tcp.local"
        records = mdns_query(mdns_port, [(service, 12)])
        instance = records[(service, 12)]
        assert instance.startswith("PS Vita (") and instance.endswith("._vitadrop._tcp.local")
        assert f"fp={fingerprint}" in records[(instance, 16)]
        assert f"at=127.0.0.1:{port}" in records[(instance, 16)]
        # Anyone on the network can send garbage to this port.
        noise = random.Random(7)
        valid = b"\0\1\0\0\0\1\0\0\0\0\0\0\x09_vitadrop\x04_tcp\x05local\0\0\x0c\0\1"
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
            for i in range(3000):
                packet = bytearray(valid + noise.randbytes(noise.randrange(40)) if i % 2 else noise.randbytes(noise.randrange(1500)))
                for _ in range(noise.randrange(6)):
                    if packet:
                        packet[noise.randrange(len(packet))] = noise.choice((0, 0x3F, 0xC0, 0xFF, noise.randrange(256)))
                udp.sendto(bytes(packet), ("127.0.0.1", mdns_port))
                if i % 50 == 0:
                    time.sleep(0.005)
        assert wait_for(lambda: answers(mdns_port, service)), "Bonjour stopped answering after malformed packets"
        srv_port, host = records[(instance, 33)]
        assert srv_port == port and records[(host, 1)] == "127.0.0.1"
        assert mdns_query(mdns_port, [(host, 1)])[(host, 1)] == "127.0.0.1"
        # The app opens: the core finishes, closes its port and says so.
        pause, yielded = directory / "core.pause", directory / "core.yielded"
        pause.write_text("1")
        assert wait_for(lambda: yielded.exists() and not port_open(port)), "core did not yield"
        # A heartbeat that stops (an app crash) gives the port back on its own.
        assert wait_for(lambda: port_open(port), timeout=30), "core did not recover from a stale app"
        assert not yielded.exists()
        # Opening the network again is a new risk, so the permission is spent again.
        assert not armed.exists() and wait_for(armed.exists, 6)
        # A clean exit of the app gives it back as well.
        pause.write_text("2")
        assert wait_for(lambda: yielded.exists() and not port_open(port))
        # Trust granted again in the app is what the core finds on its return.
        app.start()
        app.request("POST", "/v2/session")
        app.stop()
        pause.unlink()
        assert wait_for(lambda: port_open(port) and not yielded.exists())
        assert client.request("GET", "/v2/session")["active"]
        # The app opens during an upload: the core says it is busy, keeps the
        # port until the block is safe, and only then steps aside.
        big = bytes(range(256)) * 8192
        path = "/v2/transfers/" + "f" * 32
        client.request("PUT", path, headers=metadata("handover.bin", big))
        connection = client.connect()
        connection.putrequest("PUT", path + "/data")
        for key, value in {"Authorization": f"Bearer {token}", "X-Offset": "0", "Content-Length": str(len(big))}.items():
            connection.putheader(key, value)
        connection.endheaders()
        connection.send(big[:len(big) // 2])
        busy = directory / "core.busy"
        for beat in range(3, 7):
            pause.write_text(str(beat))
            assert wait_for(busy.exists, 3), "core did not report the request in flight"
            assert not yielded.exists(), "core yielded in the middle of a block"
            connection.send(big[len(big) // 2 + (beat - 3) * len(big) // 8:len(big) // 2 + (beat - 2) * len(big) // 8])
            time.sleep(0.6)
        reply = connection.getresponse()
        assert reply.status == 200 and json.loads(reply.read())["offset"] == len(big)
        connection.close()
        assert wait_for(lambda: yielded.exists() and not busy.exists() and not port_open(port))
        app.start()
        assert app.request("POST", path + "/finish")["complete"], "the app could not finish the core's upload"
        app.stop()
        print("PASS host: background core serves, yields to the app and answers Bonjour", flush=True)
    finally:
        core.terminate()
        core.wait(timeout=10)
        core.stdout.close()
        log.close()
        bad = (directory / "core.log").read_text(errors="replace")
        if "AddressSanitizer" in bad or "runtime error:" in bad:
            raise AssertionError(f"Core sanitizer detected an error: {bad[-3000:]}")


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
    with tempfile.TemporaryDirectory(prefix="vitadrop-core-", dir=ROOT / "build") as temporary:
        test_core(Path(temporary))
    if args.simulator:
        with tempfile.TemporaryDirectory(prefix="vitadrop-ios-", dir=ROOT / "build") as temporary:
            test_ios(Path(temporary), args.simulator, args.size)
    if args.ui_simulator:
        with tempfile.TemporaryDirectory(prefix="vitadrop-ui-", dir=ROOT / "build") as temporary:
            test_ios_ui(Path(temporary), args.ui_simulator)


if __name__ == "__main__":
    main()
