# Contexto da tradução

Tudo o que uma sessão nova precisa saber está nesta pasta. Nenhuma conversa anterior é necessária.

**Para começar ou continuar:** leia [SESSION_HANDOFF.md](SESSION_HANDOFF.md), [CONTEXT.md](CONTEXT.md) e
[TRANSLATION_GUIDE.md](TRANSLATION_GUIDE.md), depois rode `python tools/localization/ptbr.py resume`.

## Uma fonte para cada coisa

Os `.json` são a fonte. Os `.md` gerados saem deles e são refeitos pelos comandos; editar um deles à mão não muda nada.

| Fonte | O que guarda | Gera |
| --- | --- | --- |
| `GLOSSARY.json` | termos: tradução, gênero, plural, variantes, estado, motivo | `GLOSSARY.md` |
| `CHARACTERS.json` | fichas e relações entre personagens | `CHARACTERS.md`, `RELATIONSHIPS.md` |
| `DECISIONS.json` | decisões de tradução com motivo e alcance | `DECISIONS.md` |
| `STORY.json` | notas por evento: ordem, exigências, o que revela | `TIMELINE.md`, com o ano e o local que o jogo informa |
| `REVIEW.json` | fila de revisão, com as respostas dadas | número em `CONTEXT.md` |
| `PROGRESS.json` | unidade em aberto, unidades concluídas e notas da sessão | `CONTEXT.md`, `SESSION_HANDOFF.md` |
| `PICTURES.json` | todas as imagens e vídeos das nove versões: refeita, mantida e por quê | conferido por `ptbr.py visual` |
| `SPANISH_PARITY.json` | a comparação de cada imagem com o espanhol oficial: função, decisão, motivo, evidência e bytes | conferido por `ptbr.py visual` |
| `SIZES.json` | as medidas do projeto antes da tradução e antes dessa comparação | `ptbr-size-report.md`, por `size_report.py` |
| `BATCHES.json` | os cinco lotes e seus números | `BATCHES.md`, `batches/PTBR-T01.md` a `PTBR-T05.md` |

| Escrito à mão | Assunto |
| --- | --- |
| [TRANSLATION_GUIDE.md](TRANSLATION_GUIDE.md) | processo, comandos, recuperação, quando um lote acaba |
| [STYLE.md](STYLE.md) | português do Brasil e vozes |
| [TERMINOLOGY.md](TERMINOLOGY.md) | como decidir um termo |
| [SPOILER_RULES.md](SPOILER_RULES.md) | o que não pode ser revelado antes da hora |
| [STORY_CONTEXT.md](STORY_CONTEXT.md) | como a história é organizada nos arquivos do jogo |
| [CONTINUITY.md](CONTINUITY.md) | como manter cinco lotes coerentes |
| [QUALITY_CHECKLIST.md](QUALITY_CHECKLIST.md) | conferência antes de fechar unidade e lote |

As traduções ficam em `../texts`. O progresso é contado a partir delas; `PROGRESS.json` só é comparado com esse número.

## O que não entra aqui

Textos do jogo, folhas de tradução e pacotes de contexto ficam em `cache/localization/pt-BR`, fora do Git. Uma evidência é o id
de um texto (`scripttext-0123456789-0`) ou o nome de um evento (`roundscript/kurabe00_00.rsc`), nunca a fala.
