# Decisões

Gerado de `DECISIONS.json` pelo comando `ptbr.py continuity --write`. Não edite à mão.

## honorifics: Honoríficos

Manter -kun, -san, -chan e senpai onde o inglês os usa; não acrescentar onde não usa. (approved, PTBR-T01)

Motivo: Marcam a relação entre as personagens e fazem parte da voz no original inglês.

## sentinel-gender: Gênero de Sentinela

"o Sentinela", "os Sentinelas" para os robôs. (approved, PTBR-T01)

Motivo: Uso brasileiro para robôs gigantes; evita concordância feminina para as máquinas.

## sentinel-number: Numeração

"Sentinela nº 13"; "Nº 13" quando o original diz só "No. 13". (approved, PTBR-T01)

Motivo: Padrão brasileiro de numeração.

## abbreviations: Siglas de atributos

HP, EP, ATK, DEF, SPD, ACC, POW, WT e BOL ficam; "Lv" vira "Nv". (approved, PTBR-T01)

Motivo: Siglas do jogo, curtas, já familiares.

## ui-style: Comandos de tela

Botões e itens de menu no infinitivo; instruções em "você" implícito no imperativo. (approved, PTBR-T01)

Motivo: STYLE.md.

## profanity: Palavrões

"shit" = "merda", "dammit" = "droga", "hell" = "diabo/inferno", "asshole" = "babaca". (approved, PTBR-T01)

Motivo: Mesma intensidade do original.

## unknown-speaker: Falas de batalha sem locutor

Sem indicação de quem fala, evitar adjetivo ou particípio com gênero. (approved, PTBR-T01)

Motivo: O jogo não informa o locutor das falas de batalha.

## hemborger: Hemborger

"hambúrger" (sem o "u"). (approved, PTBR-T01)

Motivo: Pronúncia antiquada de quem vem dos anos 1940; manter nos outros lotes.

## credits: Créditos

Traduzir os títulos de função; nomes de pessoas e empresas ficam. (approved, PTBR-T01)

Motivo: Nomes próprios e razões sociais não se traduzem.

## no-cu: Sigla do Controle Universal

UC é sempre "Controle Universal", por extenso; nunca a sigla. (approved, PTBR-T02)

Motivo: A sigla em português é um palavrão.

## battle-voices: Vozes de batalha

O número da voz não é o do Sentinela por suposição: 10 Ogata, 11 Sekigahara, 12 Hijiyama, 13 Kurabe, 14 Shinonome, 15 Fuyusaka, 16 Kisaragi, 17 Minami, 19 Miura, 20 Amiguchi, 21 Takamiya, 22 Gouto, 23 Yakushiji. (approved, PTBR-T02)

Motivo: As funções KIHEI_HP_ZERO_<PILOTO> de battlescript/bt_common.rsc ligam cada número ao piloto.

## witch: Bruxo e bruxa

"bruxo" quando a palavra é de Juro, "bruxa" quando é de Megumi. (approved, PTBR-T02)

Motivo: 魔女 e witch não marcam o gênero de quem fala; o português marca.

## road-names: Nomes de vias

Tsuwabuki Bypass = Contorno Tsuwabuki; Motorway = Rodovia. (approved, PTBR-T02)

Motivo: São os nomes brasileiros; "Desvio" se lê como obstrução e "autoestrada" é português europeu.

## school-years: Anos escolares

grade school = primário; middle school = ginásio; high school = colégio. (approved, PTBR-T02)

Motivo: Palavras da época de 1985 e curtas para a caixa.

## manager: Assistente do atletismo

Manager de clube escolar = "Assistente". (approved, PTBR-T02)

Motivo: マネージャー é quem ajuda o clube, não um gerente.

## interruption: Fala interrompida

O travessão final do inglês vira reticências. (approved, PTBR-T02)

Motivo: As caixas do jogo e a leitura brasileira pedem reticências; o corte continua claro.

## mainframe-case: Mainframe

"mainframe" em minúscula no meio da frase, como o inglês; maiúscula só no título do arquivo. (approved, PTBR-T02)

Motivo: É a máquina, não um nome próprio.

## caption-codes: Legendas de lugar

Os asteriscos e os sinais < > das legendas ficam na mesma ordem; a legenda não é quebrada por conta própria. (approved, PTBR-T02)

Motivo: São códigos de animação e de tamanho do jogo.

## own-texts: Textos de uma só edição

O que só existe numa edição é traduzido do original dela e fica em LINKS.json, não em texts. (approved, PTBR-T02)

Motivo: O inglês não tem o texto e um vínculo seria inventado.

## innerlocitor-one-form: Grafia de innerlocitor

"innerlocitor", minúscula no meio da frase; "Innerlocitor" como nome da Nuvem de Pensamentos e no começo da frase. (approved, PTBR-T03)

Motivo: A Nuvem de Pensamentos dizia "Inner-lossiter" e as falas "innerlocitor": o jogador não reconheceria a mesma palavra.

## loop-lines: Falas repetidas do loop de Ogata

A mesma frase da estação Kamazumi tem sempre a mesma tradução; só muda quando muda quem fala ou para quem. (approved, PTBR-T03)

Motivo: O jogador reconhece a volta do loop pela repetição.

## station-times: Horas da estação

Relógio de 24 horas, "17h12" e "17h20", na legenda, no bilhete e na fala. (approved, PTBR-T03)

Motivo: O japonês traz １７時１２分; "5h12" em português é madrugada.

## apostrophe-ta: 'tá e tá

Só Yuki e Ogata escrevem "'tá", "'tô", "'tava"; os outros informais escrevem "tá", "tô". (approved, PTBR-T03)

Motivo: É a marca das duas vozes de rua desde o T01 e o T02.

## wajima-tu: Wajima diz "tu"

"tu" com verbo na terceira pessoa é só de Wajima e da turma dele. (approved, PTBR-T03)

Motivo: Separa o valentão de Yuki e de Ogata, que dizem "você".

## ida-hint: Rosto que lembra Ida

Shinonome diz que Amiguchi "lembra alguém"; o nome de Ida só na frase seguinte. (approved, PTBR-T03)

Motivo: O inglês diz "him" e revela o nome uma linha depois.

## shinonome-lies: Contradições de Shinonome

Cada acusação dela fica afirmada como ela a afirma, sem "parece" nem "acho" a mais ou a menos. (approved, PTBR-T03)

Motivo: A história dela depende de o jogador acreditar e depois duvidar.

## managed-people: Pessoas "managed"

"administrados", também entre aspas na fala de Ogata. (approved, PTBR-T03)

Motivo: 管理. A palavra é estranha para pessoas também no original, e Ogata a repete por isso.

## masculine-ore: "Eu..." de Shinonome ao despertar

Fica "Eu..."; o 俺 japonês (eu masculino) não tem forma em português e o inglês não o marca. (approved, PTBR-T03)

Motivo: Ambiguidade do original; explicar seria revelar.

## onishi-ogre: Onishi, o Ogro

Apelido com vírgula e artigo; "o Ogro" sozinho quando o inglês encurta. (approved, PTBR-T03)

Motivo: 鬼の尾西; já é a forma do T01.

## morimura-doctor: Doutora ou professora Morimura

森村博士 e "Professor Morimura" são a cientista de 2188: "doutora Morimura", "a doutora". 森村先生 e "Ms. Morimura" são a professora do colégio: "professora Morimura", "a professora". (approved, PTBR-T04)

Motivo: Em português "professora" serve às duas e apagaria a prova de Gouto, que depende de saber de qual delas se fala.

## gouto-formal: Como Gouto trata Morimura

"a senhora" para a professora, a doutora e a doutora no corpo de criança. (approved, PTBR-T04)

Motivo: Ele a respeita em qualquer corpo, e a forma mantém a dúvida sobre quem ela é.

## kiriko-feminine: Kiriko no feminino

Feminino em tudo até Sekigahara revelar quem ela é (hijiyama00_100); depois, o que cada falante sabe. (approved, PTBR-T04)

Motivo: O original só revela a identidade ali.

## hijiyama-innerlocitor: Hijiyama erra a palavra

"inerlossítor" só quando o inglês de Hijiyama escreve "inner-lossiter"; os outros dizem "innerlocitor". (approved, PTBR-T04)

Motivo: Ele é de 1945 e repete de ouvido uma palavra que não conhece.

## sentinel-16-feminine: A nº 16

"a nº 16" quando é quem fala (a IA de Tomi) e "o nº 16" quando é a máquina. (approved, PTBR-T04)

Motivo: No depoimento o número é o nome da testemunha.

## shift-intransitive: Saltar

"saltar" não leva objeto: "fazer alguém saltar", "ser forçado a saltar". "Transferir" quando o japonês é 転送. (approved, PTBR-T04)

Motivo: "Saltar pessoas" em português é pular por cima delas.

## bj-the-two: "The two of them" de BJ

Fica "a dupla" (kisaragi00_43): BJ não diz quem são. (approved, PTBR-T04)

Motivo: O T04 não mostra outra coisa; 二人が揃うなら também não diz.

## sick-teacher: Professor que diz que Natsuno está doente

Masculino. (approved, PTBR-T04)

Motivo: Nenhuma cena do T04 mostra esse professor; 先生 não marca o gênero e o masculino genérico do português vale.

## izumi-fine: "Fine." em ogata00_45

"Tudo bem." (approved, PTBR-T04)

Motivo: A fala hesitante (い…いいけど) serve a quem ainda se apresenta como Kurabe e a Izumi; o T04 não a repete.

## data-units-number: Unidades de dados do BJ

92,16 milhões. (approved, PTBR-T04)

Motivo: O japonês diz ９２１６万; o inglês leu 9.216 milhões por engano.

## stuck-here: "Stuck in a loop" de Gouto

"Ficaríamos presos aqui". (approved, PTBR-T04)

Motivo: O inglês contradiz a frase anterior, em que o Aegis impede o loop; o japonês diz só que o objetivo dela não está ali.

## should-menus: Menus "I should..."

"O que fazer?", com as escolhas no infinitivo. (approved, PTBR-T04)

Motivo: 移動する. "Eu devia..." não combina com as escolhas.

## archive-titles: Títulos do Arquivo de Eventos

O título do evento é o mesmo no arquivo, no fluxograma e na Nuvem de Pensamentos. (approved, PTBR-T05)

Motivo: O jogador procura no arquivo o que viu no fluxograma.

## mystery-highlights: Destaques dos Arquivos de Mistério

Cada par de colchetes do original fica em volta do mesmo nome ou termo; três textos têm um par a menos onde a repetição do nome soaria errada em português. (approved, PTBR-T05)

Motivo: Os colchetes são o destaque que o jogo pinta.

## quoted-dialogue: Falas citadas nos arquivos

A fala citada repete o texto publicado no diálogo, palavra por palavra. (approved, PTBR-T05)

Motivo: São provas que o jogador compara.

## ogata-voce: Como Ogata trata os outros

"você", também no encerramento; "tu" é só de Wajima e da turma dele. (approved, PTBR-T05)

Motivo: É como ele fala nos cinco lotes.

## tomi-ta: Contrações de Tomi

Tomi escreve "tô", "tá", "tava", sem apóstrofo, em todos os lotes; a androide fala formal. (approved, PTBR-T05)

Motivo: A mesma pessoa não pode mudar de voz entre dois capítulos.

## war-of-2064: A batalha de 2064

kisaragi e shinonome citam 2064, mesmo onde o inglês de uma prévia diz 2024. (approved, PTBR-T05)

Motivo: A fala completa, em japonês e em inglês, diz 2064.

## six-named-people: Nomes que o original omite

Ficam quatro nomes que o japonês diz ou sem os quais a frase apontaria para outra pessoa; dois saíram (kisaragi e okino). (approved, PTBR-T05)

Motivo: Nenhum deles revela nada: a pessoa está na cena ou foi citada na fala anterior.

## air-cooled: A moto do Amiguchi

"refrigeração a ar", como no inglês. (approved, PTBR-T05)

Motivo: O japonês diz refrigeração líquida; não há outra cena que decida.

## kurabe-teacher: Kurabe e a professora Morimura

Kurabe trata a professora por "a senhora". Com a Chihiro jovem das memórias continua "você". (approved, PTBR-T05)

Motivo: O japonês diz 先生; as versões oficiais usam vous, Sie, lei e usted com a professora, e tu e du com a jovem.

## radio-speakers: Quem fala no rádio de batalha

A pessoa vem do número que o script de batalha passa com o texto e, nas legendas, dos milhares do número da voz. Gênero, tratamento e apóstrofos seguem essa pessoa. (approved, PTBR-T05)

Motivo: Os 1.236 textos de rádio têm uma pessoa só cada um; people.py tem os números.

## doubt-as-it-is: "The Sentinel as it is" no singular e no plural

"Os Sentinelas como estão" nos dois registros. (approved, PTBR-T05)

Motivo: É a mesma fala; uma edição corrigiu o número do inglês e o japonês não tem plural.

## doubt-sector-3: Legenda "<<Sector *3>> Destroyed City>"

"<<Setor *3 >><Cidade destruída>": as duas partes da legenda abertas e fechadas. (approved, PTBR-T05)

Motivo: O original perdeu a marca que abre a segunda parte; as outras legendas a têm.

## doubt-memories: "has already begun" e "had already begun"

"já tinha começado" nos dois registros. (approved, PTBR-T05)

Motivo: É a mesma fala, corrigida numa atualização; a cena conta um fato passado.

## doubt-gone: "He's gone..." depois da saída

"Ele foi embora...", e não "morreu". (approved, PTBR-T05)

Motivo: A pessoa acabou de sair da cena.

## doubt-brought-in: "A Sentinel Brought In"

"Um Sentinela levado à doca": sem captura. (approved, PTBR-T05)

Motivo: O resumo do evento conta o transporte para a doca; "apreendido" acusava alguém que o texto não acusa.

## doubt-epilogue: O retorno de BJ no fim

Yuki e Shu chegam juntos e a filha é dos dois; BJ volta para Miura e Minami. (approved, PTBR-T05)

Motivo: O resumo do evento e as versões oficiais dizem o mesmo.

## doubt-first-time: Okino e o cérebro de Hijiyama

"Mas não é a primeira vez": Okino já o tinha visto ao ajustar o código. (approved, PTBR-T05)

Motivo: A versão espanhola oficial diz o mesmo; não revela o motivo.

## doubt-registered: Registro do piloto

"Registrado como piloto daquela unidade". (approved, PTBR-T05)

Motivo: Cada Sentinela aceita quem está registrado nele; "that Sentinel" é a unidade.

## doubt-kurabe-found: Quem Yakushiji encontra nas ruínas

Kurabe, com o nome na frase; "ele" só depois. (approved, PTBR-T05)

Motivo: Dois nomes femininos e masculinos na mesma frase deixariam a ação sem dono.

## doubt-motorcycle: Refrigeração da moto de Amiguchi

"Refrigeração líquida". (approved, PTBR-T05)

Motivo: O japonês diz 水冷; o "air-cooled" do inglês é um engano.

## doubt-wallet: "Black Wallet"

"Carteira preta". (approved, PTBR-T05)

Motivo: É o objeto: as quatro línguas oficiais dizem carteira.
