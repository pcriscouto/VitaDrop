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
- **Núcleo no Mac:** `vitadrop-host --core --port N --mdns-port N` roda o supervisor real. O teste cobre a troca com o app no meio de um bloco, o app que trava, a revogação e pacotes mDNS malformados. Com `--ip <IP da rede> --mdns-port 5353`, dá para vê-lo com `dns-sd -B _vitadrop._tcp`. Não prova memória nem estabilidade dentro do SceShell; isso só o console mostra.
- **Prévias:** `vita-preview.sh` compila a interface do Vita sobre um substituto do `vita2d` e desenha cada estado em `build/vita-preview/`. A prova final é sempre o console.

## Protocolo (resumo)

- **Pareamento:** o QR traz endereço, porta, impressão digital SHA-256 do certificado e um segredo de uso único. O iPhone fixa o certificado e troca o segredo por um token guardado no Keychain, depois que alguém aperta ✕ no Vita.
- **Confiança (`/v2/session`):** o ✕ do pareamento autoriza o iPhone e fica gravado em `trust.state`, preso ao resumo do token atual. `DELETE` ou ○ no Vita revoga, também de forma persistente; depois disso, `POST` pede ✕ de novo.
- **Descoberta:** o receptor anuncia `_vitadrop._tcp` por mDNS, com a impressão digital do certificado em `fp` e o endereço em `at`. O `at` muda o registro TXT quando o endereço muda; sem isso, o iOS não avisa o app. O iPhone só aceita o anúncio com a impressão do Vita pareado e só troca o endereço salvo depois que o console prova ter o certificado.
- **Núcleo em segundo plano (`vitadrop_core.suprx`):** `core_supervisor.c` roda o mesmo servidor sem tela, dentro do SceShell. Não pareia (`pair_in_app`) nem pede ✕ (`confirmation_unavailable`). Também não inicia a rede: espera a do sistema, para não tomar o lugar dela.
- **Carga do núcleo:** a tela inicial carrega os plugins antes da biblioteca de rede. Por isso todas as importações são opcionais (`_stub_weak`); uma única rígida faz o sistema recusar o plugin sem avisar. `scripts/check-core-imports.py` confere isso a cada build. A biblioteca C é iniciada na thread do próprio núcleo, porque guarda estado num espaço por thread que outros plugins também usam. A primeira linha do `core.log` é gravada antes de tudo: sem ela, o plugin não foi carregado.
- **Trava de partida:** o núcleo apaga `core.armed` antes de qualquer outra coisa e antes de abrir a rede, e só o recria depois de 90 s sem falha. Sem o arquivo, `module_start` encerra na hora. Assim, uma falha custa no máximo uma partida do console. O `core.log` tem uma linha antes de cada passo; a última indica onde parou.
- **Troca entre app e núcleo:** os dois dividem porta, identidade e pasta, então só um atende por vez. O app mantém um sinal em `core.pause`. O núcleo termina o pedido em curso (avisando em `core.busy`), fecha a porta e grava `core.yielded`; só então o app atende. O núcleo retoma quando o app fecha ou fica 20 s sem sinal.
- **Transferência (`/v2/transfers/<id>`):**
  - `PUT` declara nome, tamanho, SHA-256 e destino.
  - `PUT .../data` envia blocos de até `block_max` bytes (32 MiB). Receptores antigos aceitam 4 MiB.
  - `POST .../finish` confere e publica o arquivo.
  - O receptor calcula o SHA-256 enquanto recebe e guarda o estado a cada bloco. Por isso a conferência final não relê o arquivo.
- **Arquivos (`/v2/directories`, `/v2/file`, `/v2/read`, `/v2/mutations`):** listar, criar pastas, ler, copiar, mover e apagar, sempre conferindo o SHA-256 informado. Os caminhos do próprio receptor e `ur0:` ficam protegidos.
- **Lixeira (`/v2/trash`):** `POST` move um arquivo ou pasta para `data/VitaDrop/trash/<id>` no mesmo cartão; `GET` lista; `DELETE` esvazia. Em `/v2/trash/<id>`, `POST` restaura e `DELETE` apaga de vez. O caminho original fica em `state/trash-<id>`, gravado antes da mudança. O que passa de 7 dias sai quando o servidor inicia ou a lista é aberta. Pastas de primeiro nível são recusadas. A operação `delete` de `/v2/mutations` continua definitiva e só serve para concluir uma mudança de pasta já conferida.

## Desempenho no Vita

- **TLS:** a cifra ChaCha20-Poly1305 é a preferida, porque o Cortex-A9 não tem instruções de AES.
- **Recepção:** uma thread decifra os dados enquanto outra grava no cartão em blocos de 1 MiB (64 KiB no núcleo) e calcula o hash.
- **CPU:** fica a 444 MHz com o app aberto. O núcleo não muda a frequência, então deve ser mais lento. Barramento e GPU continuam no padrão, porque subi-los causou travamento da GPU num Vita Slim.
- **Medida real:** cerca de 2,2 MB/s num Vita Slim com iPhone 15 Pro Max.
