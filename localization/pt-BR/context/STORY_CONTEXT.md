# Como a história está organizada

O que os arquivos do jogo provam. Interpretação da trama vai para `STORY.json`, com evidência.

| Conceito | De onde vem | Certeza |
| --- | --- | --- |
| Rota | prefixo do script: `kurabe00_…`, `ending00_…` | comprovada |
| Evento | um arquivo `roundscript/<rota>00_<número>.rsc` | comprovada |
| Cena | função dentro do script | comprovada |
| Ordem das falas numa cena | ordem dos comandos na função | comprovada, exceto em desvios |
| Escolha | comando `select_id`; na folha, `kind: choice` | comprovada; o destino de cada opção não é lido |
| Ano | `other/saveplacelist.bin`; Event Archive em `other/historylist.bin` | comprovada; alguns eventos não têm ano |
| Local | `other/roundlist.bin`, número em `stagename` | comprovada |
| Quem fala | gravação de voz, ator do script, nome mostrado | ver `confidence` |
| Com quem fala | outras vozes da mesma cena | provável, só com duas pessoas |
| Ordem narrativa e exigências | fluxograma, `other/branchparam.bin` | **não lida**; anote em `STORY.json` quando houver evidência |
| O que o jogador já sabe | nenhum arquivo diz | anote em `STORY.json` |

- O número do evento **não** é a ordem da história, e eventos vizinhos podem não ter relação.
- As rotas são liberadas em ordem livre: não suponha que o jogador viu outra rota, a não ser que o evento exija.
- Um texto que aparece em várias rotas tem um só dono; os outros lotes o leem (`shown_in_other_batches`).
- Posição incerta: preencha `ambiguous` em `STORY.json` e deixe a ordem vazia.

## Campos de `STORY.json`

`summary`, `timeline`, `narrative_order`, `chronological_order`, `requires`, `before`, `after`, `choices`, `branches`,
`known_by_characters`, `known_by_player`, `not_revealed_yet`, `ambiguous`, `evidence`. Um evento com nota precisa de `evidence`.
