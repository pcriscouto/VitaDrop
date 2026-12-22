# Desenvolvimento

## Estrutura

| Pasta | Conteúdo |
| --- | --- |
| `receiver/` | Receptor em C. Roda no Vita (`main_vita.c`) e no Mac para testes (`main_host.c`), com a mesma lógica de armazenamento, protocolo e TLS. |
| `ios/` | App SwiftUI. O projeto Xcode é gerado por XcodeGen a partir de `ios/project.yml`. |
| `scripts/` | Dependências, compilação, testes de integração, prévias das telas do Vita e geração da arte. |
| `mockup/` | Protótipo navegável do design (HTML). |
| `docs/` | Tutorial e imagens. |

## Pré-requisitos

- **Mac:** Xcode, [XcodeGen](https://github.com/yonaskolb/XcodeGen), Python 3 (com Pillow para as prévias e a arte), CMake e Git.
- **Vita:** [VitaSDK](https://vitasdk.org/) com `libvita2d` instalada pelo `vdpm`. Configure `VITASDK` e coloque `$VITASDK/bin` no `PATH`.

Os scripts baixam Mbed TLS 3.6.2, com SHA-256 conferido, e QR Code Generator v1.8.0, num commit fixo, para `.deps/`. As builds vão para `build/`.

## Compilar

```sh
scripts/build-receiver.sh host      # receptor para o Mac (testes)
scripts/build-receiver.sh vita      # build/vita/VitaDrop.vpk e vitadrop_core.suprx
xcodegen generate --spec ios/project.yml
open ios/VitaDrop.xcodeproj         # escolha sua equipe de assinatura
```

Depois de mudar o ícone do iPhone, rode `python3 scripts/make-vita-art.py`. Ele gera, a partir do mesmo ícone, o `icon0.png`, a LiveArea e o logo usados no Vita.

## Testes

```sh
python3 scripts/test-integration.py                                  # receptor no Mac
python3 scripts/test-integration.py --simulator <UUID>               # + cliente Swift real
python3 scripts/test-integration.py --ui-simulator <UUID>            # + interface SwiftUI
scripts/vita-preview.sh                                              # PNG de cada tela do Vita
```

- **Receptor no Mac:** roda em loopback, numa pasta temporária. Cobre pareamento, confiança e revogação, limites, queda no meio de um bloco, reinício, journal corrompido, hash calculado durante o recebimento (inclusive com o estado ausente ou danificado), cache de hash, mover, copiar e apagar. Cobre também a lixeira. Roda com `-DVD_SANITIZE=ON` (ASan/UBSan) e com ThreadSanitizer.
- **Cliente Swift:** usa a implementação Swift real contra o receptor do Mac, com interrupção, retomada, lixeira, fila com o Vita ausente e conferência independente do SHA-256.
- **Campainha no Mac:** `vitadrop-host --doorbell N` roda o mesmo protocolo do plugin. O teste cobre desafio repetido, estranho, app ocupado, toque duplo, revogação e pacotes malformados. Abrir o app de verdade só o console mostra.
- **Descoberta no Mac:** com `--auto-confirm --ip <IP da rede> --mdns-port 5353`, dá para ver o receptor com `dns-sd -B _vitadrop._tcp`. O teste cobre pacotes mDNS malformados.
- **Menu Compartilhar:** `ShareUITests` abre o Fotos num simulador com fotos, compartilha uma e confere que ela chegou à fila (esquema `VitaDropHardware`).
- **Prévias:** `vita-preview.sh` compila a interface do Vita sobre um substituto do `vita2d` e desenha cada estado em `build/vita-preview/`. A prova final é sempre o console.

## Protocolo (resumo)

- **Pareamento:** o QR traz endereço, porta, impressão digital SHA-256 do certificado e um segredo de uso único. O iPhone fixa o certificado e troca o segredo por um token guardado no Keychain, depois que alguém aperta ✕ no Vita.
- **Confiança (`/v2/session`):** o ✕ do pareamento autoriza o iPhone e fica gravado em `trust.state`, preso ao resumo do token atual. `DELETE` ou ○ no Vita revoga, também de forma persistente; depois disso, `POST` pede ✕ de novo.
- **Descoberta:** o receptor anuncia `_vitadrop._tcp` por mDNS, com a impressão digital do certificado em `fp` e o endereço em `at`. O `at` muda o registro TXT quando o endereço muda; sem isso, o iOS não avisa o app. O iPhone só aceita o anúncio com a impressão do Vita pareado e só troca o endereço salvo depois que o console prova ter o certificado.
- **Campainha (`vitadrop_core.suprx`):** `main_doorbell.c` roda no SceShell e ouve UDP na porta 8089. O iPhone pede um desafio e responde com um HMAC-SHA256 dele; a chave é o conteúdo de `trust.state`. O plugin então abre o app com `sceAppMgrLaunchAppByUri` e grava `core.rung`, para o app saber que deve se fechar sozinho. Com outro app aberto, responde "ocupado". Não abre duas vezes em menos de 30 s: um segundo pedido durante a abertura a derruba e pode levar o sistema junto. Protocolo em `domain/doorbell.h`.
- **Por que não receber no plugin:** o SceShell tem cerca de 50 MB para tudo e quase nada livre. Até a 1.32 o plugin era o receptor inteiro, com mais de 1 MB. A 1.31 impediu o console de ligar. A 1.32 desistiu por ler pouca memória livre, mas essa leitura não vale na tela inicial: na 1.33 ela deu −1024 KB com o console funcionando. A falta de memória é a causa provável, não confirmada. O plugin atual não usa heap nem estado da biblioteca C, e o build falha se ele passar de 64 KB.
- **Carga do plugin:** a tela inicial carrega os plugins antes da biblioteca de rede. Por isso todas as importações são opcionais (`_stub_weak`); uma única rígida faz o sistema recusar o plugin sem avisar. `scripts/check-core-imports.py` confere isso a cada build. A primeira linha do `core.log` é gravada antes de tudo: sem ela, o plugin não foi carregado.
- **Trava de partida:** o plugin apaga `core.armed` antes de qualquer outra coisa e só o recria depois de 30 s ouvindo sem falha. Sem o arquivo, `module_start` encerra na hora. Até lá, `core.retry` guarda mais uma tentativa, para que desligar o Vita cedo não conte como falha. Assim, uma falha custa no máximo duas partidas do console. `core.ready` diz ao app que a campainha está ouvindo nesta partida.
- **Menu Compartilhar (`VitaDropShare`):** a extensão só copia os arquivos para `Inbox/<id>` no grupo `group.com.pedrocouto.vitadrop`; uma pasta `.partial` ainda está sendo copiada. O app a transforma num lote com o mesmo id, já na fila, ao abrir. O grupo precisa existir na conta de desenvolvedor; sem ele, a compilação para o iPhone falha na assinatura.
- **Transferência (`/v2/transfers/<id>`):**
  - `PUT` declara nome, tamanho, SHA-256 e destino.
  - `PUT .../data` envia blocos de até `block_max` bytes (32 MiB). Receptores antigos aceitam 4 MiB.
  - `POST .../finish` confere e publica o arquivo.
  - O receptor calcula o SHA-256 enquanto recebe e guarda o estado a cada bloco. Por isso a conferência final não relê o arquivo.
- **Arquivos (`/v2/directories`, `/v2/file`, `/v2/read`, `/v2/mutations`):** listar, criar pastas, ler, copiar, mover e apagar, sempre conferindo o SHA-256 informado. Os caminhos do próprio receptor e `ur0:` ficam protegidos.
- **Instalação (`/v2/install`):** `POST` com o caminho e o SHA-256 de um `.vpk` que já está no Vita. O receptor confere o ZIP inteiro (`infrastructure/vpk.c`), pede ✕ no console **sempre**, extrai para `data/VitaDrop/install`, gera o `head.bin` e entrega ao instalador do sistema (`scePromoterUtilityPromotePkgWithRif`). A resposta sai só no fim. Recusas voltam como 422 com um código `vpk_…`. No Mac, uma pasta faz o papel do instalador.
- **Acesso total do app:** desde a 1.40, o `eboot.bin` é `UNSAFE`, porque o instalador do sistema não atende apps comuns. Com isso, todo arquivo criado precisa dar leitura e escrita ao sistema (`0006`); sem elas o console devolve `80010016`. O Mac não mostra esse erro. O plugin não instala nada.
- **Lixeira (`/v2/trash`):** `POST` move um arquivo ou pasta para `data/VitaDrop/trash/<id>` no mesmo cartão; `GET` lista; `DELETE` esvazia. Em `/v2/trash/<id>`, `POST` restaura e `DELETE` apaga de vez. O caminho original fica em `state/trash-<id>`, gravado antes da mudança. O que passa de 7 dias sai quando o servidor inicia ou a lista é aberta. Pastas de primeiro nível são recusadas. A operação `delete` de `/v2/mutations` continua definitiva e só serve para concluir uma mudança de pasta já conferida.

## Desempenho no Vita

- **TLS:** a cifra ChaCha20-Poly1305 é a preferida, porque o Cortex-A9 não tem instruções de AES.
- **Recepção:** uma thread decifra os dados enquanto outra grava no cartão em blocos de 1 MiB e calcula o hash.
- **CPU:** fica a 444 MHz com o app aberto. Barramento e GPU continuam no padrão, porque subi-los causou travamento da GPU num Vita Slim.
- **Medida real:** cerca de 2,2 MB/s num Vita Slim com iPhone 15 Pro Max.
