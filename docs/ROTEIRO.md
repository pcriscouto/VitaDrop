# Roteiro e riscos

Estado em 21 de dezembro de 2026. A proposta VitaDrop 2 descreve a visão; este arquivo diz o que existe, o que falta e o que pode dar errado.

## Fase 1: receber sem abrir o app

| Item | Estado |
| --- | --- |
| Servidor em segundo plano (`vitadrop_core.suprx`) | Implementado. Testado no Mac, **não testado no Vita** |
| Descoberta pelo nome (Bonjour) | Implementado. Testado no Mac com o código do iPhone, não testado entre Vita e iPhone |
| Confiança persistente, revogável com ○ | Implementado e testado no Mac |
| Fila no iPhone com o Vita desligado | Não feito. Hoje o envio tenta por cerca de 45 s e depois pede para retomar |

## Portão: testar no console

As fases seguintes dependem destes resultados. Faça na ordem e pare no primeiro que falhar.

1. **Só o VPK, sem o plugin.** Parear, enviar um arquivo pequeno e um grande, fechar e abrir o app, revogar com ○ e autorizar de novo.
2. **Plugin.** A tela inicial abre? O `core.log` mostra `servindo em …`? Se mostrar `memoria insuficiente`, o plugin desistiu e não atrapalha o sistema.
3. **Troca de lugar.** Abrir o app durante um envio em segundo plano: ele deve esperar o bloco terminar, e o envio continuar.
4. **App suspenso.** Com o app aberto, apertar PS e esperar 30 s. O plugin deve assumir. Se o app suspenso segurar a porta 53481, o plugin usa outra e a anuncia.
5. **Repouso.** Dormir e acordar o Vita; o iPhone deve reencontrá-lo.
6. **Jogo pesado.** Uma hora de jogo com e sem envio: travamentos, queda de quadros, velocidade.
7. **Bateria.** Duas horas parado com e sem o plugin.

## Riscos conhecidos

| Risco | Situação e saída |
| --- | --- |
| Memória da tela inicial | O plugin usa cerca de 3,5 MB. Se faltar, ele se desativa. Saída: diminuir buffers ou usar um processo próprio |
| Acesso permanente | O iPhone autorizado pode enviar, mover e apagar sem ✕ enquanto o Vita estiver acordado. Pastas do sistema seguem protegidas. Melhoria: lixeira de 7 dias no Vita em vez de apagar |
| Uma conexão por vez | Um aparelho da rede local pode ocupar o servidor por até 30 s. Melhoria: limite menor antes da autenticação |
| Anúncio falso na rede | Outro aparelho pode copiar a impressão digital pública e desviar a busca. O TLS recusa a conexão, então nada vaza, mas o envio falha até o Vita real reaparecer. Melhoria: só trocar o endereço salvo depois de conferir o certificado |
| Lote aberto durante troca de rede | A tela de vários arquivos guarda o endereço de quando foi aberta. Fechar e abrir resolve |
| Um iPhone só | Parear outro iPhone substitui o anterior |

## Próximos passos, em ordem

1. Passar pelo portão acima.
2. Fila no iPhone, entregue ao abrir o app com o Vita por perto. O iOS não garante envio em segundo plano a qualquer hora.
3. Extensão Compartilhar, ligada à mesma fila.
4. Instalar VPK pelo iPhone, **sempre com confirmação**: um VPK pode pedir acesso total ao console.
5. Lixeira e, depois, cópias de saves. Os saves são cifrados e presos ao console e à conta, e não podem ser copiados com o jogo aberto. Precisam de uma prova própria.

A ordem mudou em relação à primeira versão da proposta: a extensão Compartilhar e a instalação vêm antes da integração com o app Arquivos, porque resolvem o uso diário com muito menos código.
