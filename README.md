<p align="center">
  <img src="docs/images/icone.png" width="128" alt="Ícone do VitaDrop">
</p>

<h1 align="center">VitaDrop</h1>

<p align="center">
  Envie arquivos do iPhone para o PS Vita pelo Wi-Fi, sem cabo, sem computador e sem servidor na nuvem.
</p>

<p align="center">
  <a href="docs/TUTORIAL.md"><b>Tutorial</b></a> ·
  <a href="../../releases/latest"><b>Baixar para o Vita (VPK)</b></a> ·
  <b>iPhone:</b> TestFlight (link em breve)
</p>

<p align="center">
  <img src="docs/images/iphone-inicio.png" width="230" alt="Tela inicial no iPhone">
  &nbsp;
  <img src="docs/images/iphone-concluido.png" width="230" alt="Arquivo entregue e verificado no iPhone">
</p>
<p align="center">
  <img src="docs/images/vita-receiving.png" width="470" alt="Vita recebendo um arquivo">
  <img src="docs/images/vita-pair.png" width="470" alt="Vita pedindo confirmação com o botão X">
</p>

## O que é

O VitaDrop tem duas partes:

- **No PS Vita**, um app homebrew que recebe os arquivos e mostra na tela o que está acontecendo.
- **No iPhone**, um app que escolhe arquivos, pastas ou lotes e os envia direto para o console pela rede local.

Ele serve para mandar ao seu Vita os seus próprios pacotes homebrew, saves, músicas, vídeos e documentos sem passar pelo computador.

## Destaques

- **Pareamento por QR Code**, com confirmação física no Vita: você aperta ✕ uma vez para autorizar o iPhone e pode revogar com ○.
- **Acha o Vita sozinho:** o iPhone reconhece o console na rede mesmo que o endereço mude.
- **Instala VPKs pelo iPhone:** o Vita mostra o que é e só instala com ✕ no console. Por isso o app pede acesso total ao ser instalado.
- **O iPhone abre o VitaDrop no Vita (experimental):** um plugin opcional e pequeno abre o app na hora do envio. Testado em um só console; veja o [tutorial](docs/TUTORIAL.md#6-deixe-o-iphone-abrir-o-vitadrop-experimental).
- **Conexão cifrada (TLS)**, com o certificado do console fixado pelo QR. Os dados não saem da sua rede.
- **Fila e retomada:** com o Vita desligado, o envio espera na fila; se o Wi-Fi cair, continua de onde parou.
- **Lixeira de 7 dias:** o que você exclui pelo iPhone pode ser restaurado.
- **Integridade garantida:** cada arquivo é conferido com SHA-256 antes de ser dado como entregue.
- **Destino à sua escolha:** `ux0:`, `uma0:` (cartão SD2Vita) e as pastas que você quiser, além de mover, localizar e organizar arquivos remotamente.
- **Interface clara nos dois aparelhos:** o Vita mostra o estado no topo e avisa quando é hora de apertar ✕.

## Requisitos

| Aparelho | Requisitos |
| --- | --- |
| PS Vita / PS TV | Desbloqueado com HENkaku/Ensō e com o [VitaShell](https://github.com/TheOfficialFloW/VitaShell) instalado. Testado num PS Vita Slim. |
| iPhone | iOS 18 ou mais recente. |
| Rede | Os dois aparelhos na mesma rede Wi-Fi. |

## Instalação rápida

1. **Vita:** baixe o `VitaDrop.vpk` da [última release](../../releases/latest), copie para `ux0:data/` e instale pelo VitaShell.
2. **iPhone:** instale pelo TestFlight. O link será publicado aqui.
3. Abra o VitaDrop nos dois aparelhos e siga o [tutorial](docs/TUTORIAL.md).

## Como funciona

```
iPhone ──HTTPS (certificado fixado pelo QR)──▶ PS Vita
  escolhe arquivos                             recebe em blocos de até 32 MiB
  lê o QR do console                           confere o SHA-256 enquanto recebe
  retoma após quedas                           grava em ux0:/uma0: com journal
```

- O receptor é escrito em C com VitaSDK, libvita2d e Mbed TLS. Ele roda no Vita e também no Mac, para testes.
- O app do iPhone é escrito em SwiftUI e usa CryptoKit, VisionKit e URLSession.
- O protocolo, a compilação e os testes estão em [docs/DESENVOLVIMENTO.md](docs/DESENVOLVIMENTO.md). O que falta e os riscos conhecidos, em [docs/ROTEIRO.md](docs/ROTEIRO.md).

## Compilar

```sh
scripts/build-receiver.sh vita          # gera build/vita/VitaDrop.vpk, com o plugin dentro
xcodegen generate --spec ios/project.yml
open ios/VitaDrop.xcodeproj             # escolha sua equipe de assinatura
```

O passo a passo está em [docs/DESENVOLVIMENTO.md](docs/DESENVOLVIMENTO.md).

## Avisos

- Projeto independente, sem vínculo com a Sony Interactive Entertainment ou com a Apple. PlayStation e PS Vita são marcas da Sony Interactive Entertainment.
- Use apenas com conteúdo que você tem direito de copiar. O VitaDrop não fornece nem facilita a obtenção de jogos.
- O software está em beta. Faça backup do cartão de memória antes de mover ou substituir arquivos importantes.

## Créditos

As bibliotecas de terceiros e suas licenças estão em [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). A paisagem em pixel art e o ícone foram feitos para este projeto.

---

**English:** VitaDrop sends files from an iPhone to a hacked PS Vita over local Wi-Fi, through pinned TLS, resumable blocks and SHA-256 verification. Get the VPK from [Releases](../../releases/latest) and follow the [tutorial](docs/TUTORIAL.md), which is in Portuguese.
