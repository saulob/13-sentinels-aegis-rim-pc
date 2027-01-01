# PTBR-T04: Terceiro grupo narrativo

Gerado por `ptbr.py batches --write`. Não edite à mão. Os números são do corpus `5df2ae0120f37a27`.

**Situação:** done, 100.00% traduzido, 100.00% revisado, 0.00% validado.

## Escopo

Traduz a campanha inteira de cada protagonista do grupo: cenas, pensamentos, escolhas e eventos ligados a ela.

| Parte | Conteúdo | Registros | Palavras | Unidades |
| --- | --- | ---: | ---: | ---: |
| `minami` | campanha de Natsuno Minami | 1.610 | 8.003 | 12 |
| `miura` | campanha de Keitaro Miura | 1.589 | 8.967 | 12 |
| `hijiyama` | campanha de Takatoshi Hijiyama | 2.009 | 11.268 | 14 |
| `gouto` | campanha de Renya Gouto | 1.383 | 8.797 | 10 |

Total: 6.591 registros, 37.035 palavras, 206.254 caracteres, cerca de 130.686 tokens de entrada e 143.584 de saída, em 48 unidades internas. 65 textos também aparecem em rotas de outros lotes; a tradução deles é feita só aqui.

## Categorias e recursos

- Categorias: REMEMBRANCE
- Tabelas: `fms/scripttext.fms`
- Eventos: 123

## Protagonistas

- Natsuno Minami
- Keitaro Miura
- Takatoshi Hijiyama
- Renya Gouto

## Dependências

- PTBR-T01 concluído
- PTBR-T02 concluído
- PTBR-T03 concluído

## Glossário e contexto necessários

- `GLOSSARY.json` na versão `1564d4e70a8e` ou mais nova
- `TRANSLATION_GUIDE.md`, `STYLE.md`, `TERMINOLOGY.md` e `SPOILER_RULES.md`
- Fichas, relações e decisões: `ptbr.py batch next` já põe na folha só as que a unidade usa

## Ordem de processamento

- As partes na ordem da tabela acima, unidade por unidade, sem pedir confirmação entre elas
- A rota diz de quem é a campanha, não quem fala: use o campo `character` de cada texto.
- Preencher as fichas dos personagens e as relações com evidência, conforme aparecem.
- Registrar em `STORY.json` o que cada evento revela, sem levar isso para falas anteriores.

## Critérios de qualidade

- `ptbr.py quality` sem falhas; cada alerta lido e corrigido ou respondido com `ptbr.py review settle`
- Itens de `QUALITY_CHECKLIST.md` conferidos

## Critérios de conclusão

- Todos os textos do lote em `reviewed` ou adiante; `translated` sozinho não conclui o lote
- `ptbr.py resume` sem divergências
- Cada voz continua reconhecível entre as rotas do lote.
- Nenhuma fala revela algo antes do evento em que o jogo revela.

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
