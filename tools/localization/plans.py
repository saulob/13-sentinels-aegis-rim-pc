"""The planning document of each of the five batches, with the numbers of the inventory. In Portuguese, for whoever translates."""
import people
import planner

SECTIONS = {
    'names': 'nomes de personagens, lugares e palavras da Thought Cloud', 'terms': 'Sentinelas, inimigos, armas e Meta-System', 'flow': 'fluxogramas e objetivos da história',
    'system': 'menus, mensagens, tutoriais, troféus e créditos', 'port': 'launcher, instalador, configurações, relatórios, atualizador, mods, cheats, F1 e F10',
    'battle': 'objetivos, resultados, legendas e rádio de batalha', 'analysis': 'Mystery Files e Event Archive', 'ending': 'encerramento',
    'unknown': 'textos sem evento identificado e tabelas novas'}
SCOPE = {
    'PTBR-T01': ('Decide o glossário e traduz tudo o que é interface, sistema e combate. É o lote que os outros quatro consultam.',
                 ['Aprovar os termos candidatos antes de traduzir textos longos: `ptbr.py glossary` lista os candidatos.',
                  'Os textos do port ficam em `launcher/localization/pt_br_ui_text.cpp`, não em `texts/`; a folha recusa importá-los.',
                  'Decidir o nome dos 13 protagonistas, dos lugares e das Sentinelas uma única vez.'],
                 ['Nenhum termo das categorias do glossário usado nos textos do lote fica sem decisão.', 'A legenda de batalha respeita a largura e o número de linhas do original.']),
    'story': ('Traduz a campanha inteira de cada protagonista do grupo: cenas, pensamentos, escolhas e eventos ligados a ela.',
              ['A rota diz de quem é a campanha, não quem fala: use o campo `character` de cada texto.', 'Preencher as fichas dos personagens e as relações com evidência, conforme aparecem.',
               'Registrar em `STORY.json` o que cada evento revela, sem levar isso para falas anteriores.'],
              ['Cada voz continua reconhecível entre as rotas do lote.', 'Nenhuma fala revela algo antes do evento em que o jogo revela.']),
    'PTBR-T05': ('Traduz Analysis, encerramento e o que sobrou, trata das imagens e revisa a tradução inteira.',
                 ['Os Mystery Files resumem revelações das 13 rotas: conferir com `ptbr.py context` o que já foi traduzido.', 'Imagens: só o que o espanhol oficial traduz (`context/SPANISH_PARITY.json`); `ptbr.py visual` lista as candidatas e `--redraw` gera o `.pic`.',
                  'Revisão integral: `ptbr.py quality`, `review` e `continuity`, depois a leitura rota por rota na ordem da `TIMELINE.md`.'],
                 ['Os cinco lotes estão em `reviewed` ou adiante.', 'A fila de revisão não tem item aberto.', '`ptbr.py parity --write` cobre Japão e Ásia com os textos traduzidos.',
                  'A auditoria de cobertura não encontra texto traduzível sem tradução.'])}
RESOURCES = {'PTBR-T05': ['Tela de título: só as letras de `gui/title.ftx`; a pintura e `gui/title.mbs` são do port, que desenha "SAIR DO JOGO"', 'texturas com texto e manuais decididos em `context/PICTURES.json`']}


def _number(value):
    return '{:,}'.format(value).replace(',', '.')


def _bullets(title, items):
    return ['', '## ' + title, ''] + ['- ' + item for item in items]


def document(row, total):
    scope, order, done = SCOPE.get(row['id'], SCOPE['story'])
    lines = ['# %s: %s' % (row['id'], row['title']), '', 'Gerado por `ptbr.py batches --write`. Não edite à mão. Os números são do corpus `%s`.' % total['corpus'], '',
             '**Situação:** %s, %.2f%% traduzido, %.2f%% revisado, %.2f%% validado.' % (
                 row['state'], *(planner.percent(row, state) for state in ('translated', 'reviewed', 'validated'))), '', '## Escopo', '', scope, '',
             '| Parte | Conteúdo | Registros | Palavras | Unidades |', '| --- | --- | ---: | ---: | ---: |']
    for name, held in row['sections'].items():
        lines.append('| `%s` | %s | %s | %s | %d |' % (name, 'campanha de ' + people.PROTAGONISTS[name] if name in people.PROTAGONISTS else SECTIONS[name],
                                                      _number(held['records']), _number(held['words']), held['units']))
    lines += ['', 'Total: %s registros, %s palavras, %s caracteres, cerca de %s tokens de entrada e %s de saída, em %d unidades internas. %s textos também aparecem em rotas de outros lotes; a tradução deles é feita só aqui.' % (
        *map(_number, (row['records'], row['words'], row['characters'], row['estimated_input_tokens'], row['estimated_output_tokens'])), row['units'], _number(row['shown_in_other_batches_too']))]
    lines += _bullets('Categorias e recursos', ['Categorias: ' + (', '.join(row['categories']) or 'nenhuma'), 'Tabelas: ' + (', '.join('`%s`' % table for table in row['resources']) or 'nenhuma'),
                                                'Eventos: %d' % len(row['events'])] + RESOURCES.get(row['id'], []))
    if row['protagonists']:
        lines += _bullets('Protagonistas', row['protagonists'])
    lines += _bullets('Dependências', ['%s concluído' % name for name in row['needs']] or ['Nenhuma: é o primeiro lote.'])
    lines += _bullets('Glossário e contexto necessários', [
        '`GLOSSARY.json` na versão `%s` ou mais nova' % total['glossary'], '`TRANSLATION_GUIDE.md`, `STYLE.md`, `TERMINOLOGY.md` e `SPOILER_RULES.md`',
        'Fichas, relações e decisões: `ptbr.py batch next` já põe na folha só as que a unidade usa'])
    lines += _bullets('Ordem de processamento', ['As partes na ordem da tabela acima, unidade por unidade, sem pedir confirmação entre elas'] + order)
    lines += _bullets('Critérios de qualidade', ['`ptbr.py quality` sem falhas; cada alerta lido e corrigido ou respondido com `ptbr.py review settle`', 'Itens de `QUALITY_CHECKLIST.md` conferidos'])
    lines += _bullets('Critérios de conclusão', ['Todos os textos do lote em `reviewed` ou adiante; `translated` sozinho não conclui o lote', '`ptbr.py resume` sem divergências'] + done)
    lines += _bullets('Testes', ['`.\\tools\\test.ps1 -Group PtBrInfrastructure`, uma vez no fim do lote, por quem mantém o projeto'])
    lines += _bullets('Arquivos que o lote atualiza', ['`localization/pt-BR/texts/*.json` e `history/*.json`, pelo comando `batch import`', '`GLOSSARY.json`, `CHARACTERS.json`, `DECISIONS.json` e `STORY.json`',
                                                      '`REVIEW.json`, `PROGRESS.json`, `BATCHES.json`, `CONTEXT.md` e `SESSION_HANDOFF.md`, pelos comandos'])
    lines += _bullets('Como continuar em outra sessão', ['`ptbr.py resume` confere o progresso real e diz a próxima unidade', '`ptbr.py batch next` prepara a folha dela com o contexto',
                                                       'Antes de parar: `ptbr.py batch import FOLHA`, mesmo incompleta, e `ptbr.py handoff`'])
    if row['known_problems']:
        lines += _bullets('Problemas conhecidos', row['known_problems'])
    return '\n'.join(lines) + '\n'


def documents(total):
    return {row['id'] + '.md': document(row, total) for row in total['batches']}
