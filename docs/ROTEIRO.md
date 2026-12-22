# Roteiro e riscos

Estado em 22 de dezembro de 2026. A proposta VitaDrop 2 descreve a visão; este arquivo diz o que existe, o que falta e o que pode dar errado.

## Fase 1: receber sem abrir o app

| Item | Estado |
| --- | --- |
| Campainha (`vitadrop_core.suprx`): o iPhone abre o VitaDrop no Vita | **Funcionou no console em 22/12/2026** (plugin 1.33, iPhone 0.3.1): esperou outro app fechar, abriu o VitaDrop e o arquivo da fila chegou. A 1.34 também passou no console no mesmo dia. Substitui o servidor dentro do plugin, que não coube na memória da tela inicial: a 1.31 impediu o console de ligar e a 1.32 desistiu por uma leitura de memória que não é confiável ali. A trava de segurança passou no console |
| Descoberta pelo nome (Bonjour) | Implementado. Testado no Mac com o código do iPhone, não testado entre Vita e iPhone |
| Confiança persistente, revogável com ○ | Implementado e testado no Mac |
| Fila no iPhone com o Vita desligado | Implementado. Testado no Mac com o código do iPhone: entrega sozinha quando o Vita aparece, com o app aberto |
| Lixeira de 7 dias no Vita | Implementado e testado no Mac |

## Portão: testar no console

As fases seguintes dependem destes resultados. Faça na ordem e pare no primeiro que falhar.

1. **Só o VPK, sem o plugin. Passou em 21/12/2026** (envios, autorização e lixeira; falta conferir a revogação)**.** Parear, enviar um arquivo pequeno e um grande, fechar e abrir o app, revogar com ○ e autorizar de novo.
2. **Plugin.** A tela inicial abre? O `core.log` mostra `campainha pronta` e depois `funcionando bem`?
3. **Toque.** Com o Vita na tela inicial, enviar pelo iPhone. O VitaDrop abre, recebe e se fecha após um minuto?
4. **Outro app aberto.** Com um jogo aberto, o envio fica na fila e o jogo não é interrompido. Repetir com o próprio VitaDrop suspenso pelo botão PS.
5. **Repouso.** Dormir e acordar o Vita; o iPhone deve reencontrá-lo.
6. **Jogo pesado.** Uma hora de jogo com o plugin ativo: travamentos e queda de quadros.
7. **Lixeira.** Excluir e restaurar um arquivo, uma pasta com subpastas e algo em `uma0:`. Mover uma pasta inteira entre pastas é o ponto a confirmar no console.
8. **Bateria.** Duas horas parado com e sem o plugin.

## Riscos conhecidos

| Risco | Situação e saída |
| --- | --- |
| Memória da tela inicial | O plugin ocupa cerca de 7 KB, mais 32 KB de thread. Antes passava de 1 MB. O build falha se passar de 64 KB |
| Não recebe durante um jogo | É o preço de abrir o app: receber dentro do jogo exigiria o servidor na memória da tela inicial, que não o comporta |
| Endereço do Vita mudou com o app fechado | A campainha usa o último endereço conhecido. Abrir o VitaDrop no Vita uma vez resolve, ou reservar o IP no roteador |
| Acesso permanente | O iPhone autorizado pode enviar, mover e apagar sem ✕ enquanto o VitaDrop estiver aberto no Vita, e pode abri-lo pela campainha. Pastas do sistema seguem protegidas, e o que o app exclui fica 7 dias na lixeira. Mover uma pasta entre cartões ainda apaga a origem, depois de conferir a cópia |
| O VitaDrop passou a pedir acesso total | O instalador do sistema exige isso desde a 1.40. O app atende a rede local, então uma falha nele pesa mais. Instalar pede ✕ no console a cada vez, e o VPK é conferido antes |
| Lixeira ocupa espaço | Nada some antes de 7 dias, nem com o cartão cheio. O app avisa e oferece esvaziar |
| Relógio do Vita errado | Com data anterior a 2024, nada expira. Uma data adiantada demais pode expirar itens antes da hora |
| Uma conexão por vez | Um aparelho da rede local pode ocupar o servidor por até 30 s. Melhoria: limite menor antes da autenticação |
| Anúncio falso na rede | Outro aparelho pode copiar a impressão digital pública e desviar a busca. O iPhone só troca o endereço salvo depois de conferir o certificado, então o aparelho falso é ignorado |
| Um iPhone só | Parear outro iPhone substitui o anterior |

## Próximos passos, em ordem

1. Passar pelo portão acima.
2. Extensão Compartilhar, ligada à fila que já existe. **Feita;** passou no iPhone e no Vita em 22/12/2026 (iPhone 0.4.0, Vita 1.34).
3. Instalar VPK pelo iPhone, **sempre com confirmação**: um VPK pode pedir acesso total ao console. **Feita;** um app de teste foi instalado no console em 22/12/2026 (Vita 1.41, iPhone 0.5.0). Falta testar um VPK grande, uma atualização e um app com acesso total.
4. Cópias de saves. Os saves são cifrados e presos ao console e à conta, e não podem ser copiados com o jogo aberto. Precisam de uma prova própria.

A ordem mudou em relação à primeira versão da proposta: a extensão Compartilhar e a instalação vêm antes da integração com o app Arquivos, porque resolvem o uso diário com muito menos código.
