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

> Para atualizar para uma versão nova, repita estes passos. O pareamento e os arquivos recebidos continuam onde estavam. Vindo da 0.1, o Vita pede ✕ mais uma vez no primeiro envio.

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
4. O ✕ que você apertou no pareamento já autoriza este iPhone. Os envios chegam sozinhos, mesmo depois de fechar e abrir o app. Para tirar o acesso, aperte **○ Revogar acesso** no Vita; o próximo envio volta a pedir ✕.

**Vita desligado ou longe?** Toque em enviar mesmo assim. O envio fica **na fila** e continua sozinho quando o Vita aparecer na rede, desde que o VitaDrop esteja aberto no iPhone: o iOS não deixa enviar com o app fechado. Vários arquivos seguem mesmo se você fechar a tela deles. Para desistir, toque em **Tirar da fila**.

<img src="images/vita-receiving.png" width="560" alt="Vita recebendo">

Durante o envio, o Vita mostra o percentual, a velocidade, o tempo restante e quanto já chegou. No fim, os dois aparelhos mostram **Recebido e verificado**: o SHA-256 do arquivo no Vita bate com o do iPhone.

## 5. Organize os arquivos

- **Mover para outra pasta pelo Vita:** depois de um recebimento, aperte **□ Mover para pasta**. Navegue com o direcional, entre nas pastas com **✕**, volte com **○**, troque entre `ux0:` e `uma0:` com **L/R** e confirme com **□ Mover aqui**.
- **Pelo iPhone:** use **Mover** ou **Localizar** no cartão do arquivo entregue, ou a aba **Explorar** para navegar nas pastas do Vita.
- **Excluir e desfazer:** o que você exclui pelo iPhone vai para a **lixeira do Vita** e fica lá por 7 dias. Em **Explorar**, toque no ícone de lixeira para restaurar, apagar de vez ou esvaziar. Enquanto está na lixeira, o item ainda ocupa espaço no cartão.

## 6. Receba com o app fechado (experimental)

O **VitaDrop Core** é um plugin que deixa o Vita recebendo em segundo plano, sem abrir o app. **Não use ainda no dia a dia:** a versão 1.31 impediu um Vita Slim de ligar até ser removida. A 1.32 gasta menos memória e tem uma trava de segurança, mas ainda não foi confirmada num console. Não pule a cópia de segurança.

1. Pareie o iPhone pelo app (seção 3). O plugin não pareia sozinho.
2. No VitaShell, abra a pasta do taiHEN: `ux0:tai/` se existir um `config.txt` nela; senão, `ur0:tai/`. Copie esse `config.txt` para um lugar seguro.
3. Copie `ux0:app/VDROP0001/vitadrop_core.suprx`, que vem com o app, para `ur0:tai/`.
4. No `config.txt`, logo abaixo da linha `*main`, acrescente a linha abaixo. Se não houver `*main`, crie-a no fim do arquivo.

   ```
   ur0:tai/vitadrop_core.suprx
   ```

5. Abra o VitaDrop no Vita e aperte **△ Permitir segundo plano**.
6. Desligue e ligue o Vita. O plugin espera 40 segundos antes de começar. Depois disso, abra o VitaDrop: a tela deve dizer **Segundo plano ativo**.

<img src="images/vita-ready.png" width="560" alt="Vita autorizado e com o segundo plano ativo">

**O que esperar:**

- O iPhone autorizado pode enviar, mover e apagar arquivos sempre que o Vita estiver acordado e no Wi-Fi. Em repouso, nada chega.
- Se você abrir o app durante um envio, ele espera o trecho atual terminar antes de assumir.
- **Trava de segurança:** o plugin gasta a permissão ao começar e só a recupera depois de 90 segundos funcionando bem. Se o Vita travar, ou for desligado antes disso, o plugin fica desligado na próxima vez, até você apertar △ de novo.
- Ao atualizar o VitaDrop, repita o passo 3 e reinicie.

**Para desfazer:** apague a linha do `config.txt` e reinicie. Se a tela inicial travar, segure o botão de energia por 30 segundos e ligue de novo: a trava deve impedir o plugin de começar. Se ainda travar, ligue segurando **L** até a tela inicial aparecer e exclua `ur0:tai/vitadrop_core.suprx` pelo VitaShell. Não restaure nem formate o console.

## Botões do Vita

| Botão | O que faz |
| --- | --- |
| ✕ | Aceita um pedido (pareamento, acesso, arquivo) ou abre uma pasta |
| ○ | Recusa um pedido, volta uma pasta ou revoga o acesso do iPhone |
| □ | Gera um novo QR ou move o último arquivo recebido |
| L / R | Troca de cartão no menu de pastas |
| △ | Permite uma tentativa do plugin de segundo plano, quando ele está desligado |
| START | Sai do app |

## Problemas comuns

| Sintoma | O que fazer |
| --- | --- |
| O iPhone não acha o Vita | Confirme que os dois estão na mesma rede e que o VitaDrop está aberto no Vita (ou o plugin ativo e o Vita acordado). Em *Ajustes › Privacidade › Rede Local*, deixe o VitaDrop ligado. |
| O endereço do Vita mudou | O iPhone procura o Vita sozinho pela rede. Se o cartão ficar em *Procurando na rede…*, toque em **Reconectar por QR**. |
| O envio parou no meio | Se aparecer *Na fila*, ele continua sozinho de onde parou quando o Vita voltar. Se não, toque em **Retomar envio**. |
| O Vita apagou a tela durante um envio longo | O VitaDrop impede a suspensão automática enquanto está aberto. Mantenha o app em primeiro plano. |
| O plugin não recebe | Veja `ux0:data/VitaDrop/core.log` no VitaShell. Se o arquivo não existir, o plugin não foi carregado: confira a linha no `config.txt`. *Memória insuficiente* quer dizer que ele se desativou; *sem iPhone pareado* pede o pareamento pelo app. |
| "O acesso foi revogado" | Abra o VitaDrop no Vita, envie de novo e aperte ✕. |
| Pouco espaço | O topo da tela do Vita mostra o espaço livre. O envio é recusado antes de começar se não couber. Esvazie a lixeira em **Explorar** para liberar espaço. |

## Privacidade

O VitaDrop não tem conta, servidor nem telemetria. Os arquivos vão direto do iPhone para o Vita pela sua rede local, com conexão cifrada.
