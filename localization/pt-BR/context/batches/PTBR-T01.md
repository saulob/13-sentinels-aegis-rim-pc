# PTBR-T01: Interface, sistema, combate e glossário

Gerado por `ptbr.py batches --write`. Não edite à mão. Os números são do corpus `5df2ae0120f37a27`.

**Situação:** done, 93.56% traduzido, 93.56% revisado, 0.00% validado.

## Escopo

Decide o glossário e traduz tudo o que é interface, sistema e combate. É o lote que os outros quatro consultam.

| Parte | Conteúdo | Registros | Palavras | Unidades |
| --- | --- | ---: | ---: | ---: |
| `names` | nomes de personagens, lugares e palavras da Thought Cloud | 455 | 939 | 5 |
| `terms` | Sentinelas, inimigos, armas e Meta-System | 1.038 | 7.746 | 9 |
| `flow` | fluxogramas e objetivos da história | 507 | 4.000 | 4 |
| `system` | menus, mensagens, tutoriais, troféus e créditos | 1.405 | 8.237 | 12 |
| `port` | launcher, instalador, configurações, relatórios, atualizador, mods, cheats, F1 e F10 | 984 | 6.863 | 9 |
| `battle` | objetivos, resultados, legendas e rádio de batalha | 2.352 | 16.808 | 20 |

Total: 6.741 registros, 44.593 palavras, 277.693 caracteres, cerca de 152.390 tokens de entrada e 170.265 de saída, em 59 unidades internas. 0 textos também aparecem em rotas de outros lotes; a tradução deles é feita só aqui.

## Categorias e recursos

- Categorias: DESTRUCTION, PORT, REMEMBRANCE, SYSTEM
- Tabelas: `fms/battlebonuslabel.fms`, `fms/battlebonusname.fms`, `fms/battleranklabel.fms`, `fms/battlesubtitle.fms`, `fms/battlewaveplanexplain.fms`, `fms/branch.fms`, `fms/charaname.fms`, `fms/cloudfixname.fms`, `fms/dbtrophylist.fms`, `fms/metaskillhelp.fms`, `fms/metaskillname.fms`, `fms/scripttext.fms`, `fms/staffroll.fms`, `fms/stagename.fms`, `fms/sysmsg.fms`, `fms/tips.fms`, `fms/transcloud.fms`, `fms/unitinfotext.fms`, `fms/weaponhelp.fms`, `fms/weaponname.fms`, `port`
- Eventos: 40

## Dependências

- Nenhuma: é o primeiro lote.

## Glossário e contexto necessários

- `GLOSSARY.json` na versão `1564d4e70a8e` ou mais nova
- `TRANSLATION_GUIDE.md`, `STYLE.md`, `TERMINOLOGY.md` e `SPOILER_RULES.md`
- Fichas, relações e decisões: `ptbr.py batch next` já põe na folha só as que a unidade usa

## Ordem de processamento

- As partes na ordem da tabela acima, unidade por unidade, sem pedir confirmação entre elas
- Aprovar os termos candidatos antes de traduzir textos longos: `ptbr.py glossary` lista os candidatos.
- Os textos do port ficam em `launcher/localization/pt_br_ui_text.cpp`, não em `texts/`; a folha recusa importá-los.
- Decidir o nome dos 13 protagonistas, dos lugares e das Sentinelas uma única vez.

## Critérios de qualidade

- `ptbr.py quality` sem falhas; cada alerta lido e corrigido ou respondido com `ptbr.py review settle`
- Itens de `QUALITY_CHECKLIST.md` conferidos

## Critérios de conclusão

- Todos os textos do lote em `reviewed` ou adiante; `translated` sozinho não conclui o lote
- `ptbr.py resume` sem divergências
- Nenhum termo das categorias do glossário usado nos textos do lote fica sem decisão.
- A legenda de batalha respeita a largura e o número de linhas do original.

## Testes

- `.\tools\test.ps1 -Group PtBrInfrastructure`, uma vez no fim do lote, por quem mantém o projeto

## Arquivos que o lote atualiza

- `localization/pt-BR/texts/*.json` e `history/*.json`, pelo comando `batch import`
- `GLOSSARY.json`, `CHARACTERS.json`, `DECISIONS.json` e `STORY.json`
- `REVIEW.json`, `PROGRESS.json`, `BATCHES.json`, `CONTEXT.md` e `SESSION_HANDOFF.md`, pelos comandos

## Como continuar em outra sessão

- `ptbr.py resume` confere o progresso real e diz a próxima unidade
- `ptbr.py batch next` prepara a folha dela com o contexto
- Antes de parar: `ptbr.py batch import FOLHA`, mesmo incompleta, e `ptbr.py handoff`
