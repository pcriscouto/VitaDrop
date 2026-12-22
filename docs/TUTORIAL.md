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

**Pelo menu Compartilhar:** no Fotos, no Arquivos ou em outro app, toque em **Compartilhar** e escolha **Enviar ao PS Vita**. Se não aparecer, toque em **Mais** e ative-o. O arquivo entra na fila, e o envio começa quando você abrir o VitaDrop no iPhone. Caracteres que o Vita não aceita no nome viram um traço. Fotos vão no formato original: o Vita não abre HEIC.

## 5. Organize os arquivos

- **Mover para outra pasta pelo Vita:** depois de um recebimento, aperte **□ Mover para pasta**. Navegue com o direcional, entre nas pastas com **✕**, volte com **○**, troque entre `ux0:` e `uma0:` com **L/R** e confirme com **□ Mover aqui**.
- **Pelo iPhone:** use **Mover** ou **Localizar** no cartão do arquivo entregue, ou a aba **Explorar** para navegar nas pastas do Vita.
- **Excluir e desfazer:** o que você exclui pelo iPhone vai para a **lixeira do Vita** e fica lá por 7 dias. Em **Explorar**, toque no ícone de lixeira para restaurar, apagar de vez ou esvaziar. Enquanto está na lixeira, o item ainda ocupa espaço no cartão.

## Instale um VPK pelo iPhone

1. Envie o arquivo `.vpk`, pelo VitaDrop ou pelo menu Compartilhar.
2. No arquivo entregue, em **Histórico** ou em **Explorar**, toque em **Instalar no Vita**.
3. O Vita mostra o nome do app, o tamanho e se ele pede **acesso total ao console**. Confira e aperte **✕** para instalar ou **○** para recusar. Há 90 segundos para responder.
4. Não feche o VitaDrop durante a instalação. No fim, o iPhone oferece mover o VPK para a lixeira.

**Instale só apps de quem você confia.** Um app com acesso total pode fazer qualquer coisa no console, e o VitaDrop não sabe dizer se ele é bom ou ruim. O VitaDrop recusa VPKs danificados, os que tentam gravar fora da própria pasta e os que usam o código de um jogo da loja, do sistema ou do próprio VitaDrop. Para atualizar o VitaDrop, use o VitaShell.

## 6. Deixe o iPhone abrir o VitaDrop (experimental)

O **VitaDrop Core** é um plugin que funciona como uma campainha. Quando você envia pelo iPhone, ele abre o VitaDrop no Vita, o arquivo chega e o app se fecha sozinho. Funcionou num Vita Slim, mas foi testado em um console só. Uma versão antiga, bem maior, impediu um Vita Slim de ligar até ser removida. Não pule a cópia de segurança.

1. Pareie o iPhone pelo app (seção 3).
2. No VitaShell, abra a pasta do taiHEN: `ux0:tai/` se existir um `config.txt` nela; senão, `ur0:tai/`. Copie esse `config.txt` para um lugar seguro.
3. Copie `ux0:app/VDROP0001/vitadrop_core.suprx`, que vem com o app, para `ur0:tai/`.
4. No `config.txt`, logo abaixo da linha `*main`, acrescente a linha abaixo. Se não houver `*main`, crie-a no fim do arquivo.

   ```
   ur0:tai/vitadrop_core.suprx
   ```

5. Abra o VitaDrop no Vita e aperte **△ Permitir campainha**.
6. Desligue e ligue o Vita e espere um minuto na tela inicial. Depois disso, o VitaDrop do Vita deve dizer **Campainha ativa**.

<img src="images/vita-ready.png" width="560" alt="Vita autorizado e com a campainha ativa">

**O que esperar:**

- Funciona com o Vita acordado, no Wi-Fi e na tela inicial. Em repouso, nada chega.
- **Com um jogo ou outro app aberto, a campainha não interrompe.** O envio fica na fila do iPhone e segue quando você sair do jogo, com o VitaDrop aberto no iPhone.
- Aberto pela campainha, o VitaDrop se fecha após um minuto sem uso. Aperte qualquer botão para mantê-lo aberto.
- Só o iPhone autorizado consegue tocar. Revogar o acesso com ○ desliga a campainha para ele.
- Para navegar nas pastas pela aba **Explorar**, toque antes em **Abrir o VitaDrop no Vita**, no cartão do Vita pareado. O botão também serve para testar a campainha.
- **Trava de segurança:** o plugin gasta a permissão ao começar e a recupera após cerca de um minuto funcionando bem. Se o Vita travar ou for desligado antes disso duas vezes seguidas, o plugin fica desligado até você apertar △ de novo.
- Ao atualizar o VitaDrop, repita o passo 3 e reinicie.

**Para desfazer:** apague a linha do `config.txt` e reinicie. Se a tela inicial travar, segure o botão de energia por 30 segundos e ligue de novo: a trava desliga o plugin depois de duas falhas seguidas. Se ainda travar, ligue segurando **L** até a tela inicial aparecer e exclua `ur0:tai/vitadrop_core.suprx` pelo VitaShell. Não restaure nem formate o console.

## Botões do Vita

| Botão | O que faz |
| --- | --- |
| ✕ | Aceita um pedido (pareamento, acesso, arquivo) ou abre uma pasta |
| ○ | Recusa um pedido, volta uma pasta ou revoga o acesso do iPhone |
| □ | Gera um novo QR ou move o último arquivo recebido |
| L / R | Troca de cartão no menu de pastas |
| △ | Permite uma tentativa da campainha, quando ela está desligada |
| START | Sai do app |

## Problemas comuns

| Sintoma | O que fazer |
| --- | --- |
| O iPhone não acha o Vita | Confirme que os dois estão na mesma rede e que o VitaDrop está aberto no Vita (ou a campainha ativa e o Vita na tela inicial). Em *Ajustes › Privacidade › Rede Local*, deixe o VitaDrop ligado. |
| O endereço do Vita mudou | O iPhone procura o Vita sozinho pela rede. Se o cartão ficar em *Procurando na rede…*, toque em **Reconectar por QR**. |
| O envio parou no meio | Se aparecer *Na fila*, ele continua sozinho de onde parou quando o Vita voltar. Se não, toque em **Retomar envio**. |
| O Vita apagou a tela durante um envio longo | O VitaDrop impede a suspensão automática enquanto está aberto. Mantenha o app em primeiro plano. |
| A campainha não abre o app | Veja `ux0:data/VitaDrop/core.log` no VitaShell. Sem o arquivo, o plugin não foi carregado: confira a linha no `config.txt`. *Sem permissão* pede o △ no app; *campainha pronta* quer dizer que ela está ouvindo. Confira também se há outro app aberto no Vita. |
| "O acesso foi revogado" | Abra o VitaDrop no Vita, envie de novo e aperte ✕. |
| Pouco espaço | O topo da tela do Vita mostra o espaço livre. O envio é recusado antes de começar se não couber. Esvazie a lixeira em **Explorar** para liberar espaço. |

## Privacidade

O VitaDrop não tem conta, servidor nem telemetria. Os arquivos vão direto do iPhone para o Vita pela sua rede local, com conexão cifrada.
