# Tutorial do VitaDrop

Este guia leva você da instalação ao primeiro arquivo recebido no PS Vita. Leva uns dez minutos na primeira vez; depois, enviar um arquivo leva poucos toques.

## Antes de começar

- **Vita desbloqueado** com HENkaku/Ensō e o [VitaShell](https://github.com/TheOfficialFloW/VitaShell) instalado.
- **iPhone com iOS 18** ou mais recente.
- **Os dois aparelhos na mesma rede Wi-Fi.** Redes de visitantes ou com "isolamento de clientes" impedem que eles se vejam.

## 1. Instale o app no Vita

1. Baixe o `VitaDrop.vpk` da [última release](../../../releases/latest).
2. Copie o arquivo para o Vita, para `ux0:data/`. Há dois jeitos:
   - **Por FTP:** no VitaShell, aperte **SELECT** para ligar o FTP. No computador, abra o endereço que aparece na tela (por exemplo `ftp://192.168.0.20:1337`) e arraste o VPK para `ux0:/data`.
   - **Por USB:** no VitaShell, aperte **START** e escolha *USB*. Depois copie o arquivo pelo computador.
3. No VitaShell, entre em `ux0:` e depois em `data`, selecione `VitaDrop.vpk` e aperte **✕**. Confirme a instalação.
4. A bolha do VitaDrop aparece na tela inicial com o ícone do app.

> Para atualizar para uma versão nova, repita estes passos. O pareamento e os arquivos recebidos continuam onde estavam.

## 2. Instale o app no iPhone

Instale o VitaDrop pelo TestFlight. O link de convite fica no [README](../README.md). Na primeira abertura, o iOS pede duas permissões:

- **Rede local:** necessária para achar o Vita no Wi-Fi. Toque em *Permitir*.
- **Câmera:** usada só para ler o QR Code de pareamento.

## 3. Pareie os aparelhos (uma vez)

<img src="images/vita-unpaired.png" width="560" alt="Tela de pareamento no Vita">

1. Abra o **VitaDrop no Vita**. A tela mostra *Conecte seu iPhone* e um QR Code. No topo aparece **Não conectado**.
2. No **iPhone**, toque em **Escanear QR Code** e aponte a câmera para a tela do Vita.
3. O Vita abre uma janela perguntando **Conectar este iPhone?**. O topo fica laranja, com **Aperte X para aceitar**.

<img src="images/vita-pair.png" width="560" alt="Pedido de confirmação no Vita">

4. Aperte **✕** no Vita. Pronto: o iPhone mostra *PS Vita pareado*.

Você tem 90 segundos para responder. Se o tempo acabar, escaneie de novo. Para parear outro iPhone, aperte **□ Novo código QR** no Vita.

## 4. Envie o primeiro arquivo

1. No iPhone, toque em **Selecione um arquivo** e escolha um item do app Arquivos. Para mandar vários itens, use **Vários arquivos ou pastas**.
2. Toque no **destino** se quiser mudar a pasta. O padrão é `ux0:data/VitaDrop/received`.
3. Toque em **Enviar ao Vita**.
4. Na primeira vez em cada abertura do app no Vita, ele pergunta **Permitir envio de arquivos?**. Aperte **✕**. A partir daí a sessão fica ativa e os próximos envios chegam sozinhos, sem apertar nada.

<img src="images/vita-receiving.png" width="560" alt="Vita recebendo">

Durante o envio, o Vita mostra o percentual, a velocidade, o tempo restante e quanto já chegou. No fim, os dois aparelhos mostram **Recebido e verificado**: o SHA-256 do arquivo no Vita bate com o do iPhone.

## 5. Organize os arquivos

- **Mover para outra pasta pelo Vita:** depois de um recebimento, aperte **□ Mover para pasta**. Navegue com o direcional, entre nas pastas com **✕**, volte com **○**, troque entre `ux0:` e `uma0:` com **L/R** e confirme com **□ Mover aqui**.
- **Pelo iPhone:** use **Mover** ou **Localizar** no cartão do arquivo entregue, ou a aba **Explorar** para navegar nas pastas do Vita.

## Botões do Vita

| Botão | O que faz |
| --- | --- |
| ✕ | Aceita um pedido (pareamento, sessão, arquivo) ou abre uma pasta |
| ○ | Recusa um pedido, volta uma pasta ou encerra a sessão |
| □ | Gera um novo QR ou move o último arquivo recebido |
| L / R | Troca de cartão no menu de pastas |
| START | Sai do app |

## Problemas comuns

| Sintoma | O que fazer |
| --- | --- |
| O iPhone não acha o Vita | Confirme que os dois estão na mesma rede e que o VitaDrop está aberto no Vita. Em *Ajustes › Privacidade › Rede Local*, deixe o VitaDrop ligado. |
| "Nenhum Vita conectado" depois de trocar de rede | O endereço do Vita mudou. Toque em **Reconectar por QR** e escaneie de novo. |
| O envio parou no meio | Reabra o VitaDrop no Vita e toque em **Retomar envio** no iPhone. Ele continua de onde parou. |
| O Vita apagou a tela durante um envio longo | O VitaDrop impede a suspensão automática enquanto está aberto. Mantenha o app em primeiro plano. |
| Pouco espaço | O topo da tela do Vita mostra o espaço livre. O envio é recusado antes de começar se não couber. |

## Privacidade

O VitaDrop não tem conta, servidor nem telemetria. Os arquivos vão direto do iPhone para o Vita pela sua rede local, com conexão cifrada.
