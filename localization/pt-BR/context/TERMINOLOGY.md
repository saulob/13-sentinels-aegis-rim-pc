# Como decidir um termo

`GLOSSARY.json` guarda o resultado; este arquivo diz como chegar a ele. Os termos são decididos no PTBR-T01.

1. `ptbr.py glossary` escreve os candidatos em `cache/localization/pt-BR/context/candidates.json`. São só sugestões.
2. Crie a entrada com `state: "proposed"`, categoria, gênero, plural e contexto. Consulte o japonês e registre em `japanese` quando
   ele mudar a escolha.
3. `ptbr.py glossary approve ID --why "motivo"`.
4. Para mudar depois: `ptbr.py glossary revise ID "nova tradução" --why "motivo"`. As traduções que usam o termo passam para
   `needs_review`; as aprovadas ficam como estão e entram na fila de revisão.

## Critérios

- **Nome próprio** fica como na versão inglesa: ordem ocidental, sem honorífico japonês. O tratamento é da relação, não do nome.
- **Lugar** com nome comum é traduzido; nome próprio, não.
- **Arma, habilidade e sistema**: traduza quando o nome descreve o que faz e cabe na tela. Senão, mantenha e explique em `why`.
- **Sigla**: mantenha a do jogo.
- **Um termo, uma tradução.** Se o mesmo termo tem dois sentidos, crie duas entradas com `context` diferente.
- `forbidden` lista as traduções recusadas; `quality` trata o uso delas como falha.
- `restrictions` diz quando o termo não pode aparecer. Se for por causa da história, use também [SPOILER_RULES.md](SPOILER_RULES.md).

Categorias: `character`, `nickname`, `place`, `school`, `organization`, `technology`, `weapon`, `sentinel`, `enemy`, `skill`,
`objective`, `system`, `science`, `time`, `story`, `interface`, `command`.
