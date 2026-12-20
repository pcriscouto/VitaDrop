const $ = (s) => document.querySelector(s),
  all = (s) => document.querySelectorAll(s);
const logo = $(".brand").outerHTML,
  dialog = $("dialog"),
  stage = $("#stage");
const files = [
  ["Lunar Valley.vpk", 512],
  ["Aurora.zip", 256],
  ["VitaDrop-teste.bin", 8],
];
const folders = ["Recebidos", "Jogos", "Emuladores", "Backups"];
const pathFor = (i) =>
  "ux0:data/VitaDrop/" + (i ? folders[i] : "received") + "/";
const records = [{ name: "Atlas.zip", size: 84, folder: 0 }];
let destination = 0,
  delivered = null,
  moving = null,
  selected = 0;
function availableName(name, folder, except = null) {
  const dot = name.lastIndexOf(".");
  let candidate = name,
    i = 2;
  while (
    records.some(
      (r) => r !== except && r.folder === folder && r.name === candidate,
    )
  ) {
    candidate = name.slice(0, dot) + " (" + i++ + ")" + name.slice(dot);
  }
  return candidate;
}
function chooseFolder(record = null) {
  moving = record;
  selected = record ? record.folder : destination;
  showFolders();
}
function showFolders() {
  const name = moving ? moving.name : files[file][0];
  const finalName = availableName(name, selected, moving);
  const current = moving ? moving.folder : destination;
  modal(
    moving ? "Mover arquivo" : "Salvar no Vita",
    '<p class="source">' +
      icons.file +
      name +
      "</p>" +
      '<div class="folders">' +
      folders
        .map(
          (label, i) =>
            '<button class="item" aria-pressed="' +
            (selected === i) +
            '" data-act="folder:' +
            i +
            '">' +
            icons["folder-open"] +
            "<span>" +
            label +
            (current === i ? " · atual" : "") +
            "<small>" +
            pathFor(i) +
            "</small></span>" +
            (selected === i ? icons.check : "") +
            "</button>",
        )
        .join("") +
      "</div>" +
      button("newFolder", "Nova pasta", "plus", "addFolder") +
      (finalName !== name
        ? '<p class="notice">Já existe um arquivo com esse nome. Para manter os dois, vamos salvar como <strong>' +
          finalName +
          "</strong>.</p>"
        : "") +
      (selected === 1
        ? "<p>Esta pasta organiza arquivos de jogos. Salvar aqui não instala o jogo.</p>"
        : "") +
      '<button data-act="applyFolder" class="action primary" ' +
      (moving && current === selected ? "disabled" : "") +
      ">" +
      (moving ? "Mover para " : "Salvar em ") +
      folders[selected] +
      "</button>",
  );
}
function newFolder() {
  modal(
    "Nova pasta",
    '<p>ux0:data/VitaDrop/</p><form id="folderForm"><input aria-label="Nome da pasta" placeholder="Nome da pasta" maxlength="18" required autocomplete="off"><p role="alert"></p><button class="action primary">Criar e selecionar</button></form>' +
      button("backFolders", "Cancelar", "", "cancel"),
  );
  const input = $("#folderForm input");
  input.focus();
  $("#folderForm").onsubmit = (e) => {
    e.preventDefault();
    const label = input.value.trim().normalize("NFC");
    if (
      !/^[\p{L}\p{N} _-]{1,18}$/u.test(label) ||
      !/[\p{L}\p{N}]/u.test(label)
    ) {
      $("#folderForm p").textContent =
        "Use letras, números, espaços, hífen ou sublinhado.";
      return;
    }
    if (
      [...folders, "received"].some(
        (f) => f.toLowerCase() === label.toLowerCase(),
      )
    ) {
      $("#folderForm p").textContent = "Essa pasta já existe.";
      return;
    }
    selected = folders.push(label) - 1;
    showFolders();
  };
}
function details(record, updated = false) {
  const folder = record ? record.folder : destination;
  modal(
    updated ? "Arquivo movido" : "Pasta no Vita",
    "<p>" +
      (record ? record.name : files[file][0]) +
      "</p><strong>" +
      folders[folder] +
      "</strong><p>" +
      pathFor(folder) +
      "</p>" +
      (record
        ? button(
            "move:" + records.indexOf(record),
            "Mover arquivo",
            "folder-open",
            "action primary",
          )
        : step === 1 || step === 2
          ? button(
              "destination",
              "Alterar pasta",
              "folder-open",
              "action primary",
            )
          : ""),
  );
}
const steps = ["Conectar", "Escolher", "Confirmar", "Transferir", "Concluído"];
const views = ["Ambos", "iPhone", "PS Vita"];
const signals =
  '<div class="bars"></div>' + icons.wifi + '<div class="battery"></div>';
$(".signals").innerHTML = signals;
$(".close").innerHTML = icons.x;
$("#reset").innerHTML = icons["rotate-ccw"];
let view = matchMedia("(max-width:850px)").matches ? 1 : 0,
  step = 3,
  percent = 64,
  file = 0,
  paused = false,
  pairing = false,
  rejected = false,
  timer,
  playing = false,
  offline = false;
const button = (act, label, icon = "", cls = "") =>
  '<button class="' +
  cls +
  '" data-act="' +
  act +
  '">' +
  (icons[icon] || "") +
  label +
  "</button>";
const bind = (node, action, title) => {
  node.dataset.act = action;
  node.title = title;
  node.setAttribute("aria-label", title);
};
function resize() {
  const area = $("main").getBoundingClientRect();
  const k = Math.min(
    (area.width - (area.width < 650 ? 24 : 90)) / stage.offsetWidth,
    (area.height - (area.height > 600 ? 48 : 22)) / stage.offsetHeight,
    view === 0 ? 1.18 : 1.45,
  );
  stage.style.setProperty("--scale", k);
}
new ResizeObserver(resize).observe($("main"));
function setView(n) {
  view = n;
  $(".phone").hidden = n === 2;
  $(".vita").hidden = n === 1;
  stage.classList.toggle("both", !n);
  stage.classList.toggle("vitaOnly", n === 2);
  $("#views").innerHTML = views
    .map((v, i) =>
      button(
        "view" + i,
        v,
        ["panels-left-right", "smartphone", "gamepad-2"][i],
      ),
    )
    .join("");
  all("#views button").forEach((b, i) =>
    b.setAttribute("aria-pressed", i === view),
  );
  resize();
}
function setTheme(light) {
  document.documentElement.classList.toggle("light", light);
  $("#theme").innerHTML = icons[light ? "moon" : "sun"];
  bind($("#theme"), "theme", light ? "Fundo escuro" : "Fundo claro");
}
for (let i = 0; i < 4; i++) {
  $(".dpad").innerHTML += '<div style="--angle:' + i * 90 + 'deg">▲</div>';
  $(".keys").innerHTML +=
    '<button disabled style="--angle:' +
    i * 90 +
    'deg"><span>' +
    ["△", "○", "×", "□"][i] +
    "</span></button>";
}
function progress(vita) {
  const size = files[file][1];
  const sent = ((percent * size) / 100).toLocaleString("pt-BR", {
    maximumFractionDigits: 1,
  });
  const stat = offline
    ? "Sem conexão"
    : paused
      ? "Em pausa"
      : percent === 100
        ? "Verificando…"
        : "Enviando";
  const speed = size / 128;
  const eta = Math.ceil(((100 - percent) * size) / 100 / speed);
  const amount = sent + " de " + size + " MB";
  const value = '<span class="percent">' + percent + "%</span>";
  return (
    '<div class="progress"><div class="row">' +
    (vita
      ? value + '<span class="meta">' + amount + "</span>"
      : "<span>" + stat + "</span>" + value) +
    '</div><div class="track" role="progressbar" aria-label="Transferência" aria-valuenow="' +
    percent +
    '"><div style="width:' +
    percent +
    '%"></div></div><div class="row meta">' +
    (paused || offline || percent === 100
      ? "<span>" + (vita ? "Progresso salvo" : amount) + "</span>"
      : (vita
          ? "<span>" + speed.toLocaleString("pt-BR") + " MB/s</span>"
          : "<span>" + amount + "</span>") +
        "<span>" +
        (eta >= 60 ? Math.floor(eta / 60) + " min " : "") +
        (eta % 60) +
        " s restantes</span>") +
    "</div></div>"
  );
}
const key = (a, k, label) => button(a, "<b>" + k + "</b>" + label);
function render() {
  const [original, size] = files[file];
  const name = step === 4 ? delivered.name : original;
  const folder = step === 4 ? delivered.folder : destination;
  const folderButton = button(
    step === 4 ? "move:" + records.indexOf(delivered) : "destination",
    "<span>" +
      (step === 4 ? "Mover de " : "Salvar em ") +
      folders[folder] +
      "</span>" +
      icons["chevron-right"],
    "folder-open",
    "destination",
  );
  const action = (a, t, i, primary = true) =>
    button(a, t, i, "action " + (primary ? "primary" : "solid"));
  let phone = "",
    vita = "",
    extra = "",
    hint = "",
    yes = "",
    no = "";
  const head = (h, p) => "<h1>" + h + "</h1><p>" + p + "</p>";
  const title = (h, p) => "<h2>" + h + "</h2><p>" + p + "</p>";
  const approve = () =>
    '<div class="vbuttons">' +
    key(yes, "×", "Aceitar") +
    key(no, "○", "Recusar") +
    "</div>";
  const switching =
    view === 1 ? action("view2", "Ver PS Vita", "gamepad-2", false) : "";
  const connected =
    '<div class="chip"><span class="dot"></span>PS Vita Slim</div>';
  if (step === 0 && !pairing) {
    phone =
      head(
        "Conectar PS Vita",
        "Abra o VitaDrop no console e use a mesma rede Wi-Fi.",
      ) + action("scan", "Escanear QR Code", "scan-line");
    vita = title(
      "Conectar iPhone",
      "Escaneie o QR Code no<br>VitaDrop do iPhone.",
    );
    extra = '<div class="qr">' + demoQR + "</div>";
    hint = button("scan", "Simular leitura", "scan-line");
  } else if (step === 0 || step === 2) {
    yes = pairing ? "pair" : "accept";
    no = "deny";
    phone =
      head(
        pairing ? "Confirmar conexão" : name,
        "Pressione × no Vita para " +
          (pairing ? "parear o iPhone." : "receber o arquivo."),
      ) +
      switching +
      button("cancel", "Cancelar", "", "cancel");
    vita =
      title(
        pairing ? "Parear iPhone?" : "Receber arquivo?",
        pairing
          ? "iPhone 15 Pro Max"
          : name + " · " + size + " MB<br>De iPhone 15 Pro Max",
      ) +
      (step === 2 ? folderButton : "") +
      approve();
    hint = "Aguardando confirmação";
  } else if (step === 1) {
    phone =
      head(
        rejected ? "Pedido recusado" : name,
        rejected
          ? "O Vita recusou o arquivo. Você pode tentar de novo."
          : size + " MB · Pronto para enviar",
      ) +
      folderButton +
      action(
        "send",
        rejected ? "Tentar novamente" : "Enviar ao Vita",
        "arrow-up",
      ) +
      button("files", "Escolher outro arquivo", "", "cancel");
    vita = title("Pronto para receber", "Conectado ao iPhone 15 Pro Max");
    hint = "Aguardando envio";
  } else if (step === 3) {
    let label = offline ? "Reconectar" : paused ? "Retomar" : "Pausar";
    yes = offline ? "recover" : "toggle";
    phone =
      "<h1>" +
      name +
      "</h1>" +
      progress(false) +
      action(
        yes,
        label,
        offline ? "wifi" : paused ? "play" : "pause",
        paused || offline,
      );
    vita =
      "<h2>" +
      (offline
        ? "Conexão perdida"
        : paused
          ? "Em pausa"
          : percent === 100
            ? "Verificando…"
            : "Recebendo") +
      "</h2><p>" +
      name +
      "</p>" +
      progress(true);
    hint =
      key(yes, "×", label) + button("details", folders[folder], "folder-open");
  } else {
    phone =
      head(
        "Envio concluído",
        name + " · " + size + " MB<br>Integridade verificada",
      ) +
      folderButton +
      action("files", "Enviar outro arquivo", "plus");
    vita = title(
      "Arquivo recebido",
      name +
        " · " +
        size +
        ' MB<br><span class="accent">Integridade verificada</span>',
    );
    vita += button(
      "details",
      folders[folder] + icons["chevron-right"],
      "folder-open",
      "destination",
    );
    hint = key("move:" + records.indexOf(delivered), "□", "Mover arquivo");
  }
  $("#ios").innerHTML =
    '<div class="top row">' +
    logo +
    '<button class="gear" data-act="settings" aria-label="Ajustes">' +
    icons.settings +
    '</button></div><div class="info">' +
    (step === 0
      ? ""
      : offline
        ? '<div class="chip">Wi-Fi desconectado</div>'
        : connected) +
    phone +
    '</div><div class="tabs">' +
    button("home", "Enviar", "send", "current") +
    button("history", "Histórico", "history") +
    "</div>";
  $("#console").innerHTML =
    '<div class="vbar">' +
    logo +
    '<div class="signals">' +
    icons[offline ? "wifi-off" : "wifi"] +
    '<div class="battery"></div></div></div><div class="vbody">' +
    vita +
    "</div>" +
    extra +
    '<div class="vfoot"><span>' +
    hint +
    "</span><span>" +
    icons["hard-drive"] +
    " 18,6 GB livres</span></div>";
  $("#mobileActions").innerHTML =
    (step === 0 && pairing) || step === 2
      ? approve() +
        (step === 2 ? button("destination", "Pasta", "folder-open") : "")
      : step === 1
        ? button("view1", "Escolher no iPhone", "smartphone")
        : hint;
  all(".keys button").forEach((b, i) => {
    const act =
      i === 2
        ? yes
        : i === 1
          ? no
          : i === 3 && step === 2
            ? "destination"
            : i === 3 && step === 4
              ? "move:" + records.indexOf(delivered)
              : "";
    b.disabled = !act;
    bind(
      b,
      act,
      act
        ? {
            pair: "Parear",
            accept: "Receber",
            deny: "Recusar",
            toggle: paused ? "Retomar" : "Pausar",
            recover: "Reconectar",
            destination: "Escolher pasta",
            [act.startsWith("move:") ? act : "move"]: "Mover arquivo",
          }[act]
        : b.textContent,
    );
  });
  all("#steps button").forEach((b, i) =>
    b.setAttribute("aria-pressed", i === step),
  );
  $("#play").innerHTML = icons[playing ? "pause" : "play"];
  bind(
    $("#play"),
    "auto",
    playing ? "Pausar demonstração" : "Reproduzir demonstração",
  );
  $(".sr").textContent = steps[step] + (step === 3 ? " " + percent + "%" : "");
}
function stop() {
  clearTimeout(timer);
  playing = false;
}
function go(n, p = 0) {
  if (n === 4 && !delivered) {
    delivered = {
      name: availableName(files[file][0], destination),
      size: files[file][1],
      folder: destination,
    };
    records.unshift(delivered);
  }
  if (n !== 4) delivered = null;
  step = n;
  percent = p;
  rejected = false;
  paused = false;
  offline = false;
  pairing = false;
  render();
}
function run() {
  playing = true;
  render();
  function tick() {
    if (dialog.open) {
      timer = setTimeout(tick, 250);
      return;
    }
    if (step === 0 && !pairing) {
      pairing = true;
      render();
    } else if (step < 3) go(step + 1);
    else if (step === 3 && percent < 100) {
      percent = Math.min(100, percent + 1);
      all(".progress").forEach((el, i) => (el.outerHTML = progress(i === 1)));
      if (percent === 100) render();
    } else {
      stop();
      go(4);
      return;
    }
    schedule();
  }
  function schedule() {
    timer = setTimeout(
      tick,
      step === 3 ? (percent === 100 ? 1150 : 115) : 2100,
    );
  }
  schedule();
}
function modal(h, content) {
  $("article").innerHTML = "<h2>" + h + "</h2>" + content;
  if (!dialog.open) dialog.showModal();
  dialog.scrollTop = 0;
}
function item(a, i, t, p) {
  return button(
    a,
    "<span>" + t + "<small>" + p + "</small></span>" + icons["chevron-right"],
    i,
    "item",
  );
}
function handle(a) {
  if (a.startsWith("view")) {
    setView(+a.slice(-1));
    render();
    return;
  }
  if (a === "theme") {
    setTheme(!document.documentElement.classList.contains("light"));
    return;
  }
  if (a === "home" && !dialog.open) return;
  if (a === "destination") {
    chooseFolder();
    return;
  }
  if (a === "newFolder") {
    newFolder();
    return;
  }
  if (a === "backFolders") {
    showFolders();
    return;
  }
  if (a.startsWith("folder:")) {
    selected = Number(a.split(":")[1]);
    showFolders();
    $(`[data-act="${a}"]`).focus();
    return;
  }
  if (a.startsWith("move:")) {
    chooseFolder(records[Number(a.split(":")[1])]);
    return;
  }
  if (a.startsWith("record:")) {
    details(records[Number(a.split(":")[1])]);
    return;
  }
  if (a === "applyFolder") {
    if (moving) {
      moving.name = availableName(moving.name, selected, moving);
      moving.folder = selected;
      details(moving, true);
    } else {
      destination = selected;
      dialog.close();
    }
    render();
    return;
  }
  const running = playing;
  if (!["guide", "history", "settings", "details"].includes(a)) stop();
  if (dialog.open) dialog.close();
  if (a.startsWith("step")) {
    const n = +a.slice(-1);
    go(n, n === 3 ? 64 : 0);
    return;
  }
  if (a.startsWith("file") && a !== "files") {
    file = +a.slice(-1);
    destination = 0;
    go(1);
    return;
  }
  switch (a) {
    case "reset":
      file = 0;
      destination = 0;
      go(0);
      break;
    case "auto":
      if (!running) {
        if (step === 4) go(0);
        paused = offline = rejected = false;
        run();
        return;
      }
      break;
    case "scan":
      pairing = true;
      if (view === 1) setView(2);
      break;
    case "deny":
    case "cancel":
      go(pairing ? 0 : 1);
      rejected = a === "deny" && step === 1;
      if (view === 2) setView(1);
      break;
    case "pair":
      go(1);
      if (view === 2) setView(1);
      break;
    case "send":
      go(2);
      if (view === 1) setView(2);
      break;
    case "accept":
      go(3);
      run();
      return;
    case "toggle":
    case "recover":
      offline = false;
      paused = a === "toggle" && !paused;
      if (!paused) {
        run();
        return;
      }
      break;
    case "lose":
      offline = true;
      break;
    case "files":
      modal(
        "Escolher arquivo",
        "<p>Arquivos de exemplo para a demonstração.</p>" +
          files
            .map(([n, s], i) => item("file" + i, "file", n, s + " MB"))
            .join(""),
      );
      break;
    case "home":
      if (running) {
        run();
        return;
      }
      break;
    case "history":
      modal(
        "Histórico",
        (step !== 4 && step !== 0
          ? item("home", "send", files[file][0], steps[step])
          : "") +
          records
            .map((r, i) =>
              item(
                "record:" + i,
                "circle-check",
                r.name,
                r.size + " MB · " + folders[r.folder] + " · Verificado",
              ),
            )
            .join(""),
      );
      break;
    case "details":
      details(delivered);
      break;
    case "settings":
      modal(
        "Ajustes",
        item("reset", "qr-code", "Novo pareamento", "Reinicia a demonstração") +
          item(
            "details",
            "folder-open",
            "Pasta no Vita",
            "Onde os arquivos ficam salvos",
          ) +
          (step === 3
            ? item(
                offline ? "recover" : "lose",
                "wifi-off",
                offline ? "Restaurar conexão" : "Simular queda de Wi-Fi",
                "Teste a retomada do envio",
              )
            : ""),
      );
      break;
    case "guide":
      modal(
        "Guia do protótipo",
        '<p>Explore as telas do iPhone e do PS Vita. Os botões nos aparelhos são interativos. Nenhum arquivo é enviado e o QR é ilustrativo.</p><p>Use as etapas para mudar de tela ou ▶ para animar a demonstração em tempo acelerado. Os tamanhos e tempos são exemplos.</p><p>Escolha a pasta no iPhone antes de enviar ou no Vita antes de aceitar. Depois, use □ no Vita ou abra o Histórico no iPhone para mover um arquivo. As pastas são simuladas e duram até recarregar a página.</p><p>No Vita, clique em × para aceitar ou ○ para recusar. No iPhone, use a engrenagem durante o envio para simular uma queda de Wi-Fi.</p><h3>Referências de UX</h3><p><a href="https://support.apple.com/pt-br/guide/iphone/-iphcd8b9f0af/ios">AirDrop</a> · escolha do destino<br><a href="https://localsend.org/">LocalSend</a> · envio pela rede local<br><a href="https://manuals.playstation.net/document/pb/psvita/cm/wifi_pc.html">PS Vita</a> · registro de dispositivos</p>' +
          button(
            "reset",
            "Começar pelo pareamento",
            "rotate-ccw",
            "action primary",
          ),
      );
      break;
  }
  render();
}
$("#steps").innerHTML = steps.map((s, i) => button("step" + i, s)).join("");
all("#steps button").forEach((b, i) => (b.dataset.number = i + 1));
bind($("#reset"), "reset", "Reiniciar demonstração");
bind($("#guide"), "guide", "Guia do protótipo");
$("#guide").insertAdjacentHTML("afterbegin", icons["circle-help"]);
$(".close").onclick = () => dialog.close();
dialog.onclick = (e) => {
  if (e.target === dialog) dialog.close();
};
document.addEventListener("click", (e) => {
  const b = e.target.closest("[data-act]");
  if (b?.dataset.act) handle(b.dataset.act);
});
setTheme(false);
setView(view);
render();
