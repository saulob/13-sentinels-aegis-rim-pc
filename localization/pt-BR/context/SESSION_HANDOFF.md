# Passagem para a próxima sessão

Gerado por `ptbr.py handoff`. Não edite à mão; as notas entram com `ptbr.py handoff TIPO "texto"`.

1. Leia [CONTEXT.md](CONTEXT.md) e [TRANSLATION_GUIDE.md](TRANSLATION_GUIDE.md).
2. Rode `python tools/localization/ptbr.py resume`: ele confere o progresso real.
3. Rode `python tools/localization/ptbr.py batch next`: ele prepara a unidade e o contexto dela.

- Lote: nenhum em aberto
- Unidade em aberto: nenhuma
- Última unidade concluída: T01-port-0008
- Próxima unidade: nenhuma
- Corpus: `a424690a47c21673`; glossário: `1564d4e70a8e`

## Decisões recentes

- A voz de batalha Nº 12 é de Takatoshi Hijiyama: KIHEI_HP_ZERO_HIJIYAMA em battlescript/bt_common.rsc usa as falas do Sentinela nº 12.
- Não revelar antes do original: Izumi é Kurabe; Miyuki Inaba é outra Tomi; a falsa Aiba é Izumi; Sekigahara não é o 426; Minami tem a chave; o que são os setores. Ver not_revealed_yet em STORY.json.
- Ambiguidades que ficam: as acusações de Shinonome, "a mulher da Liga das Trevas", a voz da cápsula e "um agente" sem nome.
- Morimura: "doutora" é a cientista de 2188 (博士), "professora" é a do colégio (先生), nos cinco lotes.
- Todas as dúvidas de tradução estão fechadas em DECISIONS.json (sick-teacher, bj-the-two, izumi-fine e as que começam por doubt-).
- "Serviço de recados", "registro de medicação" e "portão principal" têm uma só forma no jogo todo; "portão" sozinho também vale.
- Imagens: seguem o espanhol oficial. O que ele redesenha está em português; placas, embalagens, rótulos de objetos, START e as imagens dos créditos mantêm a arte original, e a descrição de cada objeto está em português. A comparação está em SPANISH_PARITY.json e a decisão sobre cada imagem em PICTURES.json.
- Os 13 vídeos do jogo, vistos do começo ao fim, não têm legenda nem mensagem; as placas da rua e da estação são cenário e não se leem.

## Termos novos

- O glossário está completo: GLOSSARY.json cobre os cinco lotes.

## Dúvidas

- O jogo não corta nem reduz texto de várias linhas, mas a largura de cada caixa é definida no código e não foi lida. O quality compara com o maior texto oficial de cada lugar; só o jogo em execução mostra como fica.

## Próximos passos

- A tradução está completa e o idioma é oferecido (released em language.json). O que resta é ler no jogo: corrigir por batch import FOLHA --why "motivo", depois readings read, review --write, quality e parity --write.
- Uma versão nova do jogo ou uma imagem nova aparece como falha em ptbr.py parity e ptbr.py visual.
