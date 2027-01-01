# PTBR-T03: Segundo grupo narrativo

Gerado por `ptbr.py batches --write`. Não edite à mão. Os números são do corpus `5df2ae0120f37a27`.

**Situação:** done, 100.00% traduzido, 100.00% revisado, 0.00% validado.

## Escopo

Traduz a campanha inteira de cada protagonista do grupo: cenas, pensamentos, escolhas e eventos ligados a ela.

| Parte | Conteúdo | Registros | Palavras | Unidades |
| --- | --- | ---: | ---: | ---: |
| `amiguchi` | campanha de Shu Amiguchi | 1.761 | 9.597 | 13 |
| `takamiya` | campanha de Yuki Takamiya | 1.821 | 9.717 | 13 |
| `kisaragi` | campanha de Tomi Kisaragi | 1.502 | 7.619 | 11 |
| `ogata` | campanha de Nenji Ogata | 1.236 | 6.596 | 9 |
| `shinonome` | campanha de Ryoko Shinonome | 1.263 | 6.382 | 9 |

Total: 7.583 registros, 39.911 palavras, 217.691 caracteres, cerca de 145.484 tokens de entrada e 159.106 de saída, em 55 unidades internas. 114 textos também aparecem em rotas de outros lotes; a tradução deles é feita só aqui.

## Categorias e recursos

- Categorias: REMEMBRANCE
- Tabelas: `fms/scripttext.fms`
- Eventos: 141

## Protagonistas

- Shu Amiguchi
- Yuki Takamiya
- Tomi Kisaragi
- Nenji Ogata
- Ryoko Shinonome

## Dependências

- PTBR-T01 concluído
- PTBR-T02 concluído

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
