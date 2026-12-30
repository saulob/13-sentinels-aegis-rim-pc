# Continuidade entre lotes

- **Dono único.** Cada texto pertence a um lote. Outro lote pode ler a tradução, não trocá-la: `batch import` recusa mudar um texto
  `reviewed` de outro lote sem `--why`.
- **Decisão não se perde.** Uma decisão aprovada só muda com `ptbr.py continuity revise ID "…" --why "…"`. A versão anterior e o
  motivo ficam no arquivo. Editar o texto à mão é detectado.
- **Mudança se espalha.** Depois de mudar termo ou decisão, `needs_review` marca o que precisa ser relido.
- **Frases iguais** podem ter sentidos diferentes. `several-senses.json`, no cache, lista as que já têm mais de uma tradução; isso
  só é erro quando quem fala, o tipo e a época também são iguais.
- **Consulta:** `ptbr.py continuity show TEXTO` acha decisões por palavra ou por id de texto; `ptbr.py glossary show TEXTO`, termos;
  `ptbr.py characters ID`, a ficha.

## Revisão integral do PTBR-T05

1. `ptbr.py quality` e `ptbr.py review` até não restar falha nem item aberto.
2. Leitura rota por rota, na ordem da `TIMELINE.md`, com `ptbr.py context UNIDADE`.
3. Por personagem: todas as falas de cada protagonista, nas 13 rotas, contra a ficha.
4. Por termo: `ptbr.py glossary show` de cada termo aprovado, nos textos de todos os lotes.
5. Mystery Files e Event Archive contra as cenas que resumem.
6. Restrições de spoiler, evento por evento.
