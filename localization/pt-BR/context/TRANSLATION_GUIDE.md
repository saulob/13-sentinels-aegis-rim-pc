# Guia de tradução

Leia antes de traduzir. As regras de voz estão em [STYLE.md](STYLE.md) e as de termos em [TERMINOLOGY.md](TERMINOLOGY.md).

## Objetivo

Uma tradução brasileira própria, fiel ao que cada personagem diz e sabe naquele momento, que soe natural para quem joga no
Brasil. A tradução não acrescenta, não censura e não explica o que o jogo deixa em aberto.

## Fonte

1. Traduza do **inglês**, na revisão mais nova que o jogador tem (USA 1.02).
2. Consulte o **japonês** quando o inglês deixar dúvida sobre quem fala, com quem, em que tom ou com que gênero.
3. Use o chinês só para desempatar.
4. Não use outra tradução de fãs, em nenhum idioma, nem serviço externo de tradução.

## Processo

```
python tools/localization/ptbr.py resume                 o progresso real e a próxima unidade
python tools/localization/ptbr.py batch next             a folha da unidade, já com o contexto dela
   preencher "translation" e "state" na folha
python tools/localization/ptbr.py batch import FOLHA     entra tudo ou nada; também serve para uma folha incompleta
```

- Siga de uma unidade para a outra sem pedir confirmação, commit ou teste. Isso vale até o fim do lote principal.
- Importe a cada unidade, mesmo incompleta. O que está só na folha pode se perder; o que foi importado, não.
- A folha traz, em `context`, só as fichas, relações, decisões, restrições e traduções anteriores que a unidade usa. Não abra o
  corpus inteiro.
- Em `translated_before`, uma sugestão é só uma sugestão. Leia `differs_in` antes de repetir.
- Campos ausentes da folha têm o valor de `left_out_when`.

## Revisão

- `translated`: traduzido e ainda não revisado.
- `reviewed`: relido em outra passada, com a cena inteira à vista.
- `validated`: revisado, sem falha em `ptbr.py quality` e com os alertas respondidos.
- `approved`: fechado. Trocar o texto exige `--why`.
- `needs_review`: algo mudou (termo, decisão, fonte) e alguém precisa reler. O jogo continua mostrando o texto.
- `blocked`: falta uma resposta. O jogo mostra o original.

`ptbr.py quality` acha regra quebrada (falha) e lugar suspeito (alerta). Ele não sabe se a frase é boa.

## O que o texto tem de manter

- Valores que o jogo preenche (`%d`, `%s`): mesma quantidade, mesmo tipo, mesma ordem.
- Marcas de cor, tamanho, posição e botão: `@c(14)…@/c`, `@s(0.95)…@/s`, `@X(-3)`, `@Y(2)`, `@#(2)`. O itálico (`@i…@/i`) pode
  sair quando não fizer sentido em português.
- O nome dos botões: não escreva "Círculo" no lugar de `@#(N)`.
- O número de linhas, sempre que der. Prefira reescrever a frase a passar de `largest`. Esse limite é a linha mais larga que
  o jogo já usa naquela tabela: uma estimativa, não uma medida da caixa.

## Quem fala

`character` é quem diz a frase. A rota (`route_of`) é só de quem é a campanha.

| `confidence` | De onde vem |
| --- | --- |
| `proven` (omitido) | nome da gravação de voz ou nome que o jogo mostra |
| `likely` | ator que o script põe em cena |
| `ambiguous` | atores diferentes em rotas diferentes |
| `unknown` | o jogo não diz. Não adivinhe: traduza sem marcar gênero e registre a dúvida |

A voz pode revelar uma identidade que a cena esconde. Veja [SPOILER_RULES.md](SPOILER_RULES.md).

## Durante o trabalho, registre

| Quando | Onde |
| --- | --- |
| um termo novo ou mudado | `GLOSSARY.json`; `ptbr.py glossary approve` ou `revise --why` |
| algo comprovado sobre um personagem ou relação | `CHARACTERS.json`, com evidência |
| uma escolha que vale para outros textos | `DECISIONS.json`; `ptbr.py continuity approve` ou `revise --why` |
| o que um evento revela ou exige | `STORY.json`, com evidência |
| uma dúvida, problema ou próximo passo | `ptbr.py handoff doubts "…"` (também `problems`, `next`, `terms`, `decisions`) |

Depois de editar um `.json`, rode `ptbr.py continuity --write`: ele confere as contradições e refaz os `.md`.

## Se a sessão cair

Rode `ptbr.py resume`. Ele conta o progresso pelas traduções existentes, conserta `PROGRESS.json`, aponta unidades marcadas como
prontas sem estarem, avisa se o jogo ou o glossário mudou e lista folhas com texto que não entrou. Um arquivo cortado dá lugar ao
último que estava inteiro.

## Quando um lote acaba

1. Todos os textos do lote em `reviewed` ou adiante.
2. `ptbr.py quality` sem falhas e `ptbr.py review` sem item aberto do lote.
3. `ptbr.py continuity` e `ptbr.py glossary` sem problemas.
4. [QUALITY_CHECKLIST.md](QUALITY_CHECKLIST.md) conferida.
5. `ptbr.py parity --write`, `ptbr.py batches --write` e `ptbr.py handoff`.

Um contador em 100% não encerra um lote; textos traduzidos e revisados, sim.
