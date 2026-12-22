# Roteiro e riscos

Estado em 21 de dezembro de 2026. A proposta VitaDrop 2 descreve a visão; este arquivo diz o que existe, o que falta e o que pode dar errado.

## Fase 1: receber sem abrir o app

| Item | Estado |
| --- | --- |
| Servidor em segundo plano (`vitadrop_core.suprx`) | **Não funciona no Vita ainda.** 1.30: recusada ao carregar. 1.31: rodou, mas o console não chegou à tela inicial, em três partidas seguidas; saiu ao ligar com L e excluir o plugin. O registro parou à espera do Wi-Fi. Causa não confirmada: memória ou abertura da rede. 1.32: metade da memória, partida adiada e trava de segurança, à espera de teste |
| Descoberta pelo nome (Bonjour) | Implementado. Testado no Mac com o código do iPhone, não testado entre Vita e iPhone |
| Confiança persistente, revogável com ○ | Implementado e testado no Mac |
| Fila no iPhone com o Vita desligado | Implementado. Testado no Mac com o código do iPhone: entrega sozinha quando o Vita aparece, com o app aberto |
| Lixeira de 7 dias no Vita | Implementado e testado no Mac |

## Portão: testar no console

As fases seguintes dependem destes resultados. Faça na ordem e pare no primeiro que falhar.

1. **Só o VPK, sem o plugin. Passou em 21/12/2026** (envios, autorização e lixeira; falta conferir a revogação)**.** Parear, enviar um arquivo pequeno e um grande, fechar e abrir o app, revogar com ○ e autorizar de novo.
2. **Plugin.** A tela inicial abre? O `core.log` mostra `servindo em …`? Se mostrar `memoria insuficiente`, o plugin desistiu e não atrapalha o sistema.
3. **Troca de lugar.** Abrir o app durante um envio em segundo plano: ele deve esperar o bloco terminar, e o envio continuar.
4. **App suspenso.** Com o app aberto, apertar PS e esperar 30 s. O plugin deve assumir. Se o app suspenso segurar a porta 53481, o plugin usa outra e a anuncia.
5. **Repouso.** Dormir e acordar o Vita; o iPhone deve reencontrá-lo.
6. **Jogo pesado.** Uma hora de jogo com e sem envio: travamentos, queda de quadros, velocidade.
7. **Lixeira.** Excluir e restaurar um arquivo, uma pasta com subpastas e algo em `uma0:`. Mover uma pasta inteira entre pastas é o ponto a confirmar no console.
8. **Bateria.** Duas horas parado com e sem o plugin.

## Riscos conhecidos

| Risco | Situação e saída |
| --- | --- |
| Memória da tela inicial | O plugin usa cerca de 2 MB, e só 0,9 MB durante a partida do console. Ele exige 3 MB livres para o sistema antes de começar. Se faltar, ele se desativa. Saída: diminuir buffers ou usar um processo próprio |
| Acesso permanente | O iPhone autorizado pode enviar, mover e apagar sem ✕ enquanto o Vita estiver acordado. Pastas do sistema seguem protegidas, e o que o app exclui fica 7 dias na lixeira. Mover uma pasta entre cartões ainda apaga a origem, depois de conferir a cópia |
| Lixeira ocupa espaço | Nada some antes de 7 dias, nem com o cartão cheio. O app avisa e oferece esvaziar |
| Relógio do Vita errado | Com data anterior a 2024, nada expira. Uma data adiantada demais pode expirar itens antes da hora |
| Uma conexão por vez | Um aparelho da rede local pode ocupar o servidor por até 30 s. Melhoria: limite menor antes da autenticação |
| Anúncio falso na rede | Outro aparelho pode copiar a impressão digital pública e desviar a busca. O iPhone só troca o endereço salvo depois de conferir o certificado, então o aparelho falso é ignorado |
| Um iPhone só | Parear outro iPhone substitui o anterior |

## Próximos passos, em ordem

1. Passar pelo portão acima.
2. Extensão Compartilhar, ligada à fila que já existe.
3. Instalar VPK pelo iPhone, **sempre com confirmação**: um VPK pode pedir acesso total ao console.
4. Cópias de saves. Os saves são cifrados e presos ao console e à conta, e não podem ser copiados com o jogo aberto. Precisam de uma prova própria.

A ordem mudou em relação à primeira versão da proposta: a extensão Compartilhar e a instalação vêm antes da integração com o app Arquivos, porque resolvem o uso diário com muito menos código.
