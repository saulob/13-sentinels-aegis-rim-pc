# PTBR-T05: Analysis, encerramento, imagens e revisão

Gerado por `ptbr.py batches --write`. Não edite à mão. Os números são do corpus `a424690a47c21673`.

**Situação:** done, 100.00% traduzido, 100.00% revisado, 0.00% validado.

## Escopo

Traduz Analysis, encerramento e o que sobrou, trata das imagens e revisa a tradução inteira.

| Parte | Conteúdo | Registros | Palavras | Unidades |
| --- | --- | ---: | ---: | ---: |
| `analysis` | Mystery Files e Event Archive | 1.524 | 33.331 | 15 |
| `ending` | encerramento | 576 | 3.508 | 5 |
| `unknown` | textos sem evento identificado e tabelas novas | 0 | 0 | 0 |

Total: 2.100 registros, 36.839 palavras, 223.734 caracteres, cerca de 81.145 tokens de entrada e 95.131 de saída, em 20 unidades internas. 3 textos também aparecem em rotas de outros lotes; a tradução deles é feita só aqui.

## Categorias e recursos

- Categorias: ANALYSIS, REMEMBRANCE
- Tabelas: `fms/historylist.fms`, `fms/mysterylist.fms`, `fms/scripttext.fms`
- Eventos: 10
- Tela de título: só as letras de `gui/title.ftx`; a pintura e `gui/title.mbs` são do port, que desenha "SAIR DO JOGO"
- texturas com texto e manuais decididos em `context/PICTURES.json`

## Dependências

- PTBR-T01 concluído
- PTBR-T02 concluído
- PTBR-T03 concluído
- PTBR-T04 concluído

## Glossário e contexto necessários

- `GLOSSARY.json` na versão `1564d4e70a8e` ou mais nova
- `TRANSLATION_GUIDE.md`, `STYLE.md`, `TERMINOLOGY.md` e `SPOILER_RULES.md`
- Fichas, relações e decisões: `ptbr.py batch next` já põe na folha só as que a unidade usa

## Ordem de processamento

- As partes na ordem da tabela acima, unidade por unidade, sem pedir confirmação entre elas
- Os Mystery Files resumem revelações das 13 rotas: conferir com `ptbr.py context` o que já foi traduzido.
- Imagens: só o que o espanhol oficial traduz (`context/SPANISH_PARITY.json`); `ptbr.py visual` lista as candidatas e `--redraw` gera o `.pic`.
- Revisão integral: `ptbr.py quality`, `review` e `continuity`, depois a leitura rota por rota na ordem da `TIMELINE.md`.

## Critérios de qualidade

- `ptbr.py quality` sem falhas; cada alerta lido e corrigido ou respondido com `ptbr.py review settle`
- Itens de `QUALITY_CHECKLIST.md` conferidos

## Critérios de conclusão

- Todos os textos do lote em `reviewed` ou adiante; `translated` sozinho não conclui o lote
- `ptbr.py resume` sem divergências
- Os cinco lotes estão em `reviewed` ou adiante.
- A fila de revisão não tem item aberto.
- `ptbr.py parity --write` cobre Japão e Ásia com os textos traduzidos.
- A auditoria de cobertura não encontra texto traduzível sem tradução.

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
