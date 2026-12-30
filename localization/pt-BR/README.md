# Português (Brasil)

A tradução exclusiva para o português do Brasil, feita especificamente para este port e incluída nele. Não é um mod, não
exige download separado e não é uma tradução oficial. Os textos do jogo, do launcher e dos menus do port estão traduzidos e
revisados, e as imagens seguem o espanhol oficial: o que é interface está em português, e placas, embalagens e outras
inscrições do cenário mantêm a arte original. As vozes continuam nos idiomas originais. Esta pasta tem os textos, as imagens, as
configurações e as regras.

Quem vai corrigir ou continuar a tradução começa por [context/README.md](context/README.md). O caminho até o jogo e as ferramentas estão em
[docs/LOCALIZATION-PTBR.md](../../docs/LOCALIZATION-PTBR.md).

| Arquivo | O que é |
| --- | --- |
| `language.json` | idioma, letras necessárias e identificação do mod gerado. `released: true` faz o launcher oferecer o idioma |
| `context/` | guia, estilo, glossário, personagens, decisões, lotes, progresso e revisão; não vai para o programa |
| `texts/<tabela>.json` | as traduções, criado por `ptbr.py batch import`; nunca contém os textos originais |
| `sources/sources-<idioma>.json` | hashes que ligam os textos japoneses e chineses aos ingleses e as traduções dos textos que só uma edição tem, criado por `ptbr.py parity --write` |
| `visual/*.pic` | só os blocos redesenhados das imagens que o jogador precisa ler, criado por `ptbr.py visual --redraw`; a decisão sobre cada imagem fica em `context/PICTURES.json` e a comparação com o espanhol oficial em `context/SPANISH_PARITY.json` |
| `history/<tabela>.json` | traduções substituídas; não vai para o programa |

## Estados

| Estado | O jogo mostra | Sentido |
| --- | --- | --- |
| `pending` | não | sem tradução |
| `translated` | sim | traduzido, sem revisão |
| `needs_review` | sim | um termo, uma decisão ou a fonte mudou: reler |
| `reviewed` | sim | relido em outra passada |
| `validated` | sim | revisado, sem falhas e com os alertas respondidos |
| `approved` | sim | fechado; mudar exige motivo |
| `stale` | não | nenhuma versão do jogo tem mais o original |
| `rejected` | não | precisa ser refeito |
| `blocked` | não | falta uma resposta |
| `ignored` | não | fica como no original de propósito |
| `unsupported` | não | a ferramenta ainda não consegue trocar |
