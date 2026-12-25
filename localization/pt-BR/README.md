# Português (Brasil)

Regras e material para a tradução brasileira. **A tradução ainda não existe**: esta pasta tem as configurações, o glossário
inicial e estas regras. As ferramentas e os formatos estão em [docs/LOCALIZATION.md](../../docs/LOCALIZATION.md).

| Arquivo | O que é |
| --- | --- |
| `language.json` | idioma, letras necessárias e identificação do mod gerado |
| `glossary.json` | termos com tradução decidida; o validador avisa quando um texto usa outra |
| `texts/<tabela>.json` | as traduções, criado pelo comando `import`; nunca contém os textos originais |

## Fonte

- Traduza do inglês. Consulte o japonês quando o inglês deixar dúvida sobre quem fala, a quem ou em que tom.
- Não use outra tradução de fãs, em nenhum idioma, como fonte. Não copie trechos de traduções de terceiros.
- Comece pela versão USA 1.02, que tem a última revisão do inglês.

## O que não pode mudar

- Os valores que o jogo preenche (`%d`, `%s`), na mesma quantidade e na mesma ordem.
- As marcas de cor, tamanho, posição e botão: `@c(14)…@/c`, `@s(0.95)…@/s`, `@X(-3)`, `@Y(2)`, `@#(2)`. O itálico
  (`@i…@/i`) pode sair quando não fizer sentido em português.
- O nome dos botões vem do próprio jogo: não escreva "Círculo" ou "Cruz" no lugar da marca `@#(N)`.

## Quebras de linha e tamanho

- Mantenha o número de linhas do original sempre que der. O português costuma ficar maior: prefira reescrever a frase a
  passar da largura avisada pelo validador.
- O aviso de largura compara com a linha mais larga dos idiomas oficiais naquela tabela. Ele não prova que o texto cabe: isso
  só se vê no jogo.

## Estilo

- Português do Brasil, com a ortografia atual. "Você" como tratamento padrão; varie só quando a relação entre os
  personagens pedir.
- Aspas curvas (“ ”), travessão (—) e reticências (…) existem nas fontes do jogo.
- Menus: verbo no infinitivo ou substantivo, só a primeira palavra com maiúscula ("Carregar jogo").
- Nomes de personagens, lugares e termos da história: decida uma vez, registre no `glossary.json` e use sempre igual.

## Textos iguais

Textos iguais são entradas separadas de propósito, porque o contexto pode mudar o sentido. Veja `same_text`, `before` e
`after` no catálogo antes de repetir uma tradução.

## Estados

- `translated`: traduzido, ainda sem revisão.
- `reviewed`: lido por outra pessoa, ou pela mesma em outro dia, de preferência com o texto visto no jogo.
