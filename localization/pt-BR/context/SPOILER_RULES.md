# Spoilers

A história é contada fora de ordem por 13 pessoas. Quem traduz sabe mais que o jogador; o texto não pode mostrar isso.

## Regra

**Uma fala só diz o que o original diz naquele evento.** O que se descobre depois, em qualquer lote, não volta para corrigir uma
fala anterior. Se a fala original engana de propósito, a tradução engana igual.

## O que vigiar

| Risco | Cuidado |
| --- | --- |
| Identidade | a voz (`voice`) pode ser de outra pessoa que não o ator em cena: `differs` fica verdadeiro. Traduza pelo que a cena mostra |
| Nome mostrado `???` | continua `???`; não use nome, parentesco nem apelido que entregue |
| Gênero escondido | o inglês evita e o português marca: reescreva para não marcar |
| Tratamento | intimidade ou respeito fora de hora revela relação |
| Tempo | `year` na folha é do jogo, para uso interno. Não escreva o ano, nem "no futuro", se a cena não disser |
| Tecnologia e origem | use o termo que o personagem conhece naquele momento |
| Intenção | ironia ou ameaça que só se entende depois fica com a mesma ambiguidade |

## Como registrar

- Em `CHARACTERS.json`, `spoilers`: `{"words": ["…"], "events": ["roundscript/…"], "why": "…"}`. Essas palavras não podem
  aparecer nesses eventos se o original não as tiver; `quality` trata como falha e a folha mostra em `must_not_reveal`.
- Em `STORY.json`, `not_revealed_yet`: o que o jogador ainda não sabe no evento.
- Uma relação que começa num evento tem `since`. Antes dele, vale a relação anterior.
- Uma afirmação que é spoiler leva `"spoiler": true`.

Arquivos gerados desta pasta, sobretudo `TIMELINE.md` e `CHARACTERS.md`, contêm spoilers. Isso é para quem traduz.
