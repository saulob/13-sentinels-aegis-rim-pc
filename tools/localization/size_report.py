"""What the Portuguese (Brazil) translation adds to the project, to the program and to what a player downloads, in bytes of the
files that are here: ptbr-size-report.json and ptbr-size-report.md. Nothing is built; a program or package that is already here
is only measured, and one with another translation is told as such. tsr-ptbr-product-tests leaves the measures of each
platform's built program. context/SIZES.json has the project and the program before the translation, the project before its
pictures were compared with the official Spanish ones, and the packages nothing here can be compared with.

    python tools/localization/size_report.py [--out FOLDER]
"""
import argparse
import hashlib
import json
import re
import subprocess
import sys
import unicodedata
import zipfile
import zlib
from collections import Counter
from pathlib import Path

import catalog as cat
import telemetry
import visual

ROOT = Path(__file__).resolve().parents[2]
LANGUAGE = ROOT / 'localization' / 'pt-BR'
CACHE = ROOT / 'cache' / 'localization'
OUT = CACHE / 'pt-BR'
MEASURED, CALCULATED, ESTIMATED, NEEDS_BUILD, NEEDS_PACKAGE, UNAVAILABLE = 'MEDIDO', 'CALCULADO', 'ESTIMADO', 'DEPENDENTE DA COMPILAÇÃO', 'DEPENDENTE DO EMPACOTAMENTO', 'NÃO DISPONÍVEL'
COMPRESSED_FROM, ALIGNED = 4096, 16  # launcher/embed_files.cmake
MOST_FILE, MOST_CACHE, MOST_REST, LARGEST = 4 << 20, 1 << 30, 3 << 20, 30
OLDER, OUTDATED, CURRENT = 'MEDIDO, ANTERIOR AO PT-BR', 'MEDIDO, DE OUTRA VERSÃO DA TRADUÇÃO', 'desta árvore'
WINDOWS, LINUX, ZIP = 'Executável Windows compilado', 'Executável Linux compilado', 'ZIP do Windows'
PROGRAMS = {WINDOWS: 'build/cmake/clang64/bin/13_sentinels_aegis_rim.exe', LINUX: 'build/cmake/linux/bin/13_sentinels_aegis_rim'}
PLATFORMS = {'windows': WINDOWS, 'linux': LINUX}
LISTS = {'texts_sha256': b'kPortugueseCorpusFiles', 'pictures_sha256': b'kPortugueseVisualFiles'}

# (key, name, what a path of it looks like, needed to develop, what of it a player gets); the first that fits decides.
CATEGORIES = (
    ('counterproofs', 'Contraprovas', r'tests/(.*counterproofs|.*defects)', 'os testes provam que falham', 'nada'),
    ('tests', 'Código de testes', r'tests/', 'testes', 'nada'),
    ('recipes', 'Receitas de arte', r'scripts/(exit_game|prompts)/', 'refaz a arte do port', 'nada'),
    ('python', 'Ferramentas Python', r'(tools|scripts)/.*\.(py|txt)$', 'autoria', 'nada'),
    ('powershell', 'Ferramentas PowerShell', r'tools/.*\.ps1$', 'testes e pacotes no Windows', 'nada'),
    ('linux', 'Ferramentas Linux', r'tools/.*\.sh$', 'testes e pacotes no Linux', 'nada'),
    ('texts', 'Textos traduzidos', r'localization/pt-BR/(texts/|language\.json)', 'a tradução', 'dentro do executável, comprimidos'),
    ('graphics', 'Imagens traduzidas', r'localization/pt-BR/visual/', 'a tradução', 'dentro do executável'),
    ('metadata', 'Ligações entre idiomas', r'localization/pt-BR/sources/', 'Japão e Ásia', 'dentro do executável, comprimidas'),
    ('glossary', 'Glossário', r'localization/pt-BR/(context/(GLOSSARY|TERMINOLOGY)|glossary)', 'consistência', 'nada'),
    ('inventories', 'Inventários', r'localization/pt-BR/context/(PICTURES|SPANISH_PARITY|SIZES|LINKS|REVIEW|PORT_REVIEW|KEPT|FITS|PROGRESS|BATCHES)\.', 'conferência', 'nada'),
    ('context', 'Contexto narrativo', r'localization/pt-BR/(context|history)/', 'continuidade da tradução', 'nada'),
    ('fonts', 'Fontes', r'assets/.*\.(ttf|otf)$', 'letras', 'dentro do executável'),
    ('art', 'Arte do port', r'assets/', 'arte do port', 'dentro do executável'),
    ('docs', 'Documentação', r'(.*\.md$|docs/|packaging/|.*README)', 'documentação', 'README e notas'),
    ('production', 'Código de produção', r'(launcher|src|gpu|server)/|CMakeLists\.txt$', 'o port', 'compilado'),
    ('other', 'Outros', r'', 'configuração', 'nada'),
)
FORMATS = {'.json': 'JSON', '.pic': 'blocos BC7 em zlib', '.py': 'Python', '.cpp': 'C++', '.h': 'C/C++', '.c': 'C', '.md': 'Markdown', '.ps1': 'PowerShell', '.sh': 'Bash', '.bin': 'binário', '.txt': 'texto', '.cmake': 'CMake'}
EMBEDDED = ('texts', 'metadata', 'graphics')


def category(path):
    return next(key for key, _, pattern, _, _ in CATEGORIES if re.match(pattern, path))


def _git(*arguments):
    try:
        run = subprocess.run(['git', '-C', str(ROOT)] + list(arguments), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=False)
    except OSError:
        return None
    return run.stdout if run.returncode == 0 else None


def files_now():
    """{path: bytes} of what Git has or would take; None without Git."""
    listed = _git('ls-files', '-z', '-co', '--exclude-standard')
    if listed is None:
        return None
    paths = {name.decode('utf-8') for name in listed.split(b'\0') if name}
    return {path: (ROOT / path).stat().st_size for path in paths if (ROOT / path).is_file()}


def files_of(commit):
    """{path: bytes} of a commit; None where its history is not here."""
    listed = _git('ls-tree', '-r', '-l', '-z', commit)
    out = {}
    for line in (listed or b'').split(b'\0'):
        facts, _, path = line.partition(b'\t')
        if path:
            size = facts.split()[3]
            out[path.decode('utf-8')] = int(size) if size.isdigit() else 0
    return out or None


def by_category(files):
    out = {key: {'files': 0, 'bytes': 0} for key, *_ in CATEGORIES}
    for path, size in files.items():
        held = out[category(path)]
        held['files'] += 1
        held['bytes'] += size
    return out


def embedded_files(language=LANGUAGE):
    """[(name, category, bytes, the bytes the program has)], as launcher/CMakeLists.txt names them."""
    out = []
    for key, files in (('texts', [language / 'language.json'] + sorted(language.glob('texts/*.json'))), ('metadata', sorted(language.glob('sources/*.json'))), ('graphics', sorted(language.glob('visual/*.pic')))):
        for file in files:
            data = file.read_bytes()
            packed = data
            if key != 'graphics' and len(data) > COMPRESSED_FROM:
                maker = zlib.compressobj(9, zlib.DEFLATED, 31)
                packed = maker.compress(data) + maker.flush()
            out.append((file.name, key, len(data), len(packed)))
    return out


def embedded_totals(files):
    out = {key: {'files': 0, 'raw': 0, 'stored': 0, 'aligned': 0} for key in EMBEDDED}
    for _, key, raw, stored in files:
        held = out[key]
        held['files'] += 1
        held['raw'] += raw
        held['stored'] += stored
        held['aligned'] += (stored + 1 + ALIGNED - 1) // ALIGNED * ALIGNED
    return out


def same_twice(files):
    """Groups of new files with the same bytes."""
    held = {}
    for path, size in files.items():
        if size:
            held.setdefault(size, []).append(path)
    out = []
    for paths in held.values():
        digests = {}
        for path in paths if len(paths) > 1 else ():
            digests.setdefault(hashlib.sha256((ROOT / path).read_bytes()).hexdigest(), []).append(path)
        out += [sorted(group) for group in digests.values() if len(group) > 1]
    return sorted(out)


def sections(data):
    """{name: bytes in the file} of what a Windows or Linux program loads: not its debug information, whose names are too long
    for a Windows section."""
    word = lambda at, size: int.from_bytes(data[at:at + size], 'little')
    if data[:2] == b'MZ':
        header = word(0x3C, 4)
        first = header + 24 + word(header + 20, 2)
        return {data[at:at + 8].rstrip(b'\0').decode('ascii', 'replace'): word(at + 16, 4) for at in range(first, first + word(header + 6, 2) * 40, 40) if data[at:at + 1] != b'/'}
    if data[:5] == b'\x7fELF\x02':
        table, size, count, names = word(0x28, 8), word(0x3A, 2), word(0x3C, 2), word(0x3E, 2)
        strings = word(table + names * size + 0x18, 8)
        rows = [table + i * size for i in range(count)]
        return {data[strings + word(at, 4):data.index(b'\0', strings + word(at, 4))].decode('ascii', 'replace'): 0 if word(at + 4, 4) == 8 else word(at + 0x20, 8) for at in rows if word(at + 8, 8) & 2}
    return {}


def _compressed(generated):
    """{name: bytes} of the compressed texts that the build's list names; older ones may lie beside them."""
    source = Path(generated) / 'pt_br_texts.cpp' if generated else None
    paths = [Path(path) for path in re.findall(r'TSR_EMBED\(\w+, "([^"]+\.gz)"\)', source.read_text(encoding='utf-8'))] if source and source.is_file() else []
    return {path.name: path.read_bytes() for path in paths if path.is_file()}


def program(data, own, language=LANGUAGE, generated=None):
    """What a program has of the translation. `generated`: the folder where the build made its compressed texts."""
    told = {name: match.group(1).decode() for name, symbol in LISTS.items() for match in [re.search(symbol + rb' ([0-9a-f]{64})', data)] if match}
    held = sections(data)
    out = {'bytes': len(data), 'loaded': sum(held.values()), 'sections': held, 'translation': 'sem PT-BR' if not told else CURRENT if told == own else 'de outra versão da tradução'}
    if told != own:
        return out
    resources = {file.name: file.read_bytes() for file in language.glob('visual/*.pic')}
    resources.update(_compressed(generated))
    times = {name: data.count(held) for name, held in resources.items()}
    out['resources'], out['resource_bytes'] = len(times), sum(len(held) for held in resources.values())
    out['absent'], out['twice'] = sorted(name for name, count in times.items() if not count), sorted(name for name, count in times.items() if count > 1)
    out['of_authoring'] = sorted(file.name for folder in ('context', 'history') for file in (language / folder).glob('*.json') if file.stat().st_size > 2000 and file.read_bytes()[1000:1100] in data)
    return out


def programs(own, root=ROOT):
    """{where: its measures} of every program and package that is here."""
    out = {}
    for name, place in PROGRAMS.items():
        built = root / place
        if built.is_file():
            out[name] = program(built.read_bytes(), own, generated=built.parents[1] / 'generated')
    for package in sorted((root / 'dist').glob('*.zip')) if (root / 'dist').is_dir() else ():
        with zipfile.ZipFile(str(package)) as held:
            name = next((one for one in held.namelist() if one.endswith('13_sentinels_aegis_rim.exe')), None)
            inside = program(held.read(name), own) if name else {'translation': 'sem PT-BR'}
            out[ZIP] = {'bytes': package.stat().st_size, 'files': len(held.namelist()), 'translation': inside['translation'], 'program_bytes': inside.get('bytes')}
    for package in sorted((root / 'dist').glob('*.AppImage')) if (root / 'dist').is_dir() else ():
        newer = package.stat().st_mtime > (LANGUAGE / 'language.json').stat().st_mtime
        out['AppImage'] = {'bytes': package.stat().st_size, 'translation': 'não verificável: comprimido' if newer else 'anterior à tradução'}
    for held in out.values():
        held['kind'] = MEASURED if held['translation'] == CURRENT else OLDER if held['translation'] in ('sem PT-BR', 'anterior à tradução') else UNAVAILABLE if held['translation'].startswith('não') else OUTDATED
    return out


def products(own, out=OUT):
    """{platform: what tsr-ptbr-product-tests measured in its built program}; one that had another translation tells nothing."""
    held = {}
    for platform in PLATFORMS:
        file = Path(out) / ('product-%s.json' % platform)
        one = cat.read_json(file) if file.is_file() else {}
        if one.get('whole') is True and all(one.get(name) == LISTS[key].decode() + ' ' + own[key] for name, key in (('texts', 'texts_sha256'), ('pictures', 'pictures_sha256'))):
            held[platform] = one
    return held


def with_products(held, built):
    """The programs, and those built elsewhere, as Linux in UbuntuBuild, by what tsr-ptbr-product-tests measured in them."""
    out = dict(held)
    for platform, one in built.items():
        out.setdefault(PLATFORMS[platform], {'bytes': one['bytes'], 'loaded': one['loaded'], 'translation': CURRENT, 'kind': MEASURED, 'measured_by': 'tsr-ptbr-product-tests'})
    return out


def program_rows(held):
    """A program's whole file, what of it is loaded, and what is distributed are three sizes, each in its own column."""
    lines = ['| O quê | Arquivo inteiro, com depuração | Seções carregadas, sem depuração | Pacote distribuído | Tradução dentro dele | Situação |', '| --- | ---: | ---: | ---: | --- | --- |']
    for name, one in held.items():
        whole, loaded, package = (_size(one['bytes']), _size(one.get('loaded')), '-') if name in PROGRAMS else ('-', '-', _size(one['bytes']))
        lines.append('| %s | %s | %s | %s | %s | %s |' % (name, whole, loaded, package, one['translation'], one['kind']))
    return lines + ['| %s | n/d | n/d | n/d | n/d | %s |' % (name, kind) for name, kind in ((WINDOWS, NEEDS_BUILD), (ZIP, NEEDS_PACKAGE), ('AppImage', NEEDS_PACKAGE), (LINUX, NEEDS_BUILD)) if name not in held]


def growth(now, before):
    """What a program gained since the one before the translation, both built in the same way and without their debug
    information, which changes with every line of code; None until both are known."""
    if not now or not before:
        return None
    resources = now['text_bytes'] + now['picture_bytes']
    return {'file': now['bytes'] - before['bytes'], 'loaded': now['loaded'] - before['loaded'], 'resources': resources, 'rest': now['loaded'] - before['loaded'] - resources,
            'code': now['sections'].get('.text', 0) - before['sections'].get('.text', 0)}


def in_ascii(text):
    """For a terminal, whose encoding is not known: letters without their accents, and ? for what has no such letter."""
    return unicodedata.normalize('NFKD', text.translate({0x2014: '-', 0x2013: '-'})).translate(dict.fromkeys(range(0x300, 0x370))).encode('ascii', 'replace').decode('ascii')


def as_lines(held, before=None):
    """The programs that are here, for the end of a build, in ASCII."""
    lines = ['PT-BR: %s, %s, %s sem depuração, tradução: %s' % (name, _size(one['bytes']), _size(one['loaded']), one['translation']) for name, one in held.items() if name in PROGRAMS]
    now = held.get(WINDOWS, {})
    lines += ['PT-BR: %s a mais que antes da tradução, sem depuração' % _size(now['loaded'] - before['loaded'])] if before and now.get('translation') == CURRENT else []
    return [in_ascii(line) for line in lines]


def cache_now(cache=CACHE):
    out = Counter()
    count = 0
    for file in cache.rglob('*') if cache.is_dir() else ():
        if file.is_file():
            out[file.relative_to(cache).parts[0]] += file.stat().st_size
            count += 1
    return {'files': count, 'bytes': sum(out.values()), 'folders': dict(sorted(out.items())), 'games': (cache / 'games').is_dir() and any((cache / 'games').iterdir())}


def measured_memory(out=OUT):
    """[the sessions of telemetry.json that tell their memory]: only what a game that ran has written."""
    file = Path(out) / 'telemetry.json'
    sessions = cat.read_json(file)['sessions'] if file.is_file() else []
    names = ('RequestedLanguage', 'MemoryBytes', 'VisualBytesKept', 'VisualBytesMade', 'VisualsMade', 'VisualReads', 'PreparationTimeMs')
    return [dict({'build': one['build']}, **{name: one['summary'][name] for name in names if name in one['summary']}) for one in sessions if 'VisualBytesKept' in one['summary']]


def largest(added, now):
    rows = []
    texts = {key: (name, development, shipped) for key, name, _, development, shipped in CATEGORIES}
    for path, grown in sorted(added.items(), key=lambda item: -item[1])[:LARGEST]:
        key = category(path)
        raw = (ROOT / path).read_bytes()
        name, development, shipped = texts[key]
        packed = len(zlib.compress(raw, 9))
        rows.append({'path': path, 'bytes': now[path], 'grown': grown, 'purpose': '%s: %s' % (name, development), 'format': FORMATS.get(Path(path).suffix, Path(path).suffix or 'texto'),
                     'origin': 'feito para o port', 'in_the_program': shipped.startswith(('dentro', 'compilado')), 'in_the_package': 'pelo executável' if shipped.startswith(('dentro', 'compilado')) else 'não',
                     'needed': True, 'compresses_to': packed, 'compressed_in_the_program': key in ('texts', 'metadata') and len(raw) > COMPRESSED_FROM or path.endswith('.pic'), 'made_by_the_build': False})
    return rows


def pictures(language=LANGUAGE):
    rows = list((visual.decisions(language) or {}).values())
    count = Counter(row['decision'] for row in rows)
    return {'rows': len(rows), 'decisions': dict(count), 'before': sum(row['bytes_before'] for row in rows), 'after': sum(row['bytes_after'] for row in rows),
            'packs_before': sum(row['bytes_before'] > 0 for row in rows), 'packs_after': sum(row['bytes_after'] > 0 for row in rows),
            'removed': [{'original': row['original'], 'bytes': row['bytes_before'], 'why': row['why']} for row in rows if row['decision'] == visual.ORIGINAL]}


def problems(report, language=LANGUAGE):
    """What in the report must not be."""
    out = []
    for name in ('now', 'before', 'five_batches'):
        state = report['states'].get(name)
        if state and (sum(one['bytes'] for one in state['categories'].values()) != state['bytes'] or sum(one['files'] for one in state['categories'].values()) != state['files']):
            out.append('%s: the categories do not add up' % name)
    for row in (visual.decisions(language) or {}).values():
        file = language / 'visual' / row['pack']
        size = file.stat().st_size if file.is_file() else 0
        if size != row['bytes_after'] or row['bytes_saved'] != row['bytes_before'] - row['bytes_after']:
            out.append('SPANISH_PARITY.json: %s has %d bytes, not %d' % (row['pack'], size, row['bytes_after']))
    if report['embedded']['graphics']['raw'] != report['pictures']['after']:
        out.append('the program would have pictures that the comparison does not name')
    out += ['%s is there twice: %s' % (group[0], ', '.join(group[1:])) for group in report['same_twice']]
    out += ['%s has %d bytes' % (path, size) for path, size in report['too_large'].items()]
    cache = report['cache']
    if cache['games']:
        out.append('copies of games are in cache/localization/games again')
    if cache['bytes'] > MOST_CACHE:
        out.append('cache/localization has %d bytes' % cache['bytes'])
    for platform, one in report['products'].items():
        grown = report['growth'][platform]
        if one['text_bytes'] + one['picture_bytes'] > one['sections'].get('.rdata', one['sections'].get('.rodata', 0)):
            out.append('%s: its constants are smaller than the translation in them' % platform)
        if grown and not 0 <= grown['rest'] <= MOST_REST:
            out.append('%s: %d bytes more than its texts and pictures' % (platform, grown['rest']))
    for name, held in report['programs'].items():
        out += ['%s: %s is there twice' % (name, one) for one in held.get('twice', ())] + ['%s: %s is not in it' % (name, one) for one in held.get('absent', ())]
        out += ['%s has %s, which only the authors need' % (name, one) for one in held.get('of_authoring', ())]
    out += ['%s was measured and is told as not built' % PLATFORMS[platform] for platform in report['products'] if PLATFORMS[platform] not in report['programs']]
    return out


def make(language=LANGUAGE, out=OUT):
    kept = cat.read_json(language / 'context' / 'SIZES.json')
    now, before = files_now(), files_of(kept['before_commit'])
    files, own = embedded_files(language), telemetry.stamps(language)
    built = products(own, out)
    report = {'format': 1, 'before_commit': kept['before_commit'], 'states': {}, 'embedded': embedded_totals(files), 'embedded_before_the_comparison': kept['embedded_five_batches'],
              'products': built, 'program_before': kept['program_before'], 'growth': {platform: growth(built.get(platform), kept['program_before'].get(platform)) for platform in PLATFORMS},
              'other_packages': kept['other_packages'], 'tested_memory': kept['tested_memory'],
              'pictures': pictures(language), 'programs': with_products(programs(own), built), 'cache': cache_now(), 'memory': measured_memory(out),
              'player': {'loose_files': 0, 'downloads': 0, 'cache_bytes': 0, 'why': 'tudo dentro do executável; a tradução é montada na memória'}, 'same_twice': [], 'too_large': {}, 'largest': [], 'changed': {}}
    for name in ('before', 'five_batches'):
        report['states'][name] = dict(kept[name], kind='MEDIDO em 2026-12-30')
    if now is None:
        report['states']['now'] = None
        return report
    report['states']['now'] = {'files': len(now), 'bytes': sum(now.values()), 'categories': by_category(now), 'kind': MEASURED}
    if before:
        report['states']['before'] = {'files': len(before), 'bytes': sum(before.values()), 'categories': by_category(before), 'kind': MEASURED}
        added = {path: size - before.get(path, 0) for path, size in now.items() if size > before.get(path, 0)}
        new = {path: size for path, size in now.items() if path not in before}
        report['changed'] = {key: {'added': sum(category(path) == key for path in new), 'removed': sum(category(path) == key for path in before if path not in now)} for key, *_ in CATEGORIES}
        report['largest'], report['same_twice'] = largest(added, now), same_twice(new)
        report['too_large'] = {path: size for path, size in new.items() if size > MOST_FILE}
    return report


def _size(count):
    return 'n/d' if count is None else '%s bytes (%.2f MiB)' % (format(count, ',').replace(',', '.'), count / (1 << 20))


def as_markdown(report):
    states, names = report['states'], {key: name for key, name, *_ in CATEGORIES}
    now, before, five = states['now'], states['before'], states['five_batches']
    lines = ['# Tamanho da tradução PT-BR', '', 'Referência anterior à tradução: commit `%s`. Medição dos arquivos que estão na árvore; nada foi compilado para este relatório.' % report['before_commit'][:10], '']
    if now:
        grown = now['bytes'] - before['bytes']
        lines += ['| Categoria | Antes do PT-BR | Antes da limpeza | Depois da limpeza | Economia | Crescimento líquido |', '| --- | ---: | ---: | ---: | ---: | ---: |']
        for key, name in [('', 'Projeto fonte completo')] + list(names.items()):
            a, b, c = ((state['categories'][key] if key else state)['bytes'] for state in (before, five, now))
            if a or b or c:
                lines.append('| %s | %s | %s | %s | %s | %s |' % (name, _size(a), _size(b), _size(c), _size(b - c), _size(c - a)))
        lines += ['', 'Crescimento do projeto: %s, %.1f%%. Arquivos: %d antes, %d antes da limpeza, %d agora.' % (_size(grown), 100 * grown / before['bytes'], before['files'], five['files'], now['files']), '',
                  '| Categoria | Arquivos antes | Agora | Novos | Removidos | % | Desenvolvimento | Jogador |', '| --- | ---: | ---: | ---: | ---: | ---: | --- | --- |']
        for key, name, _, development, shipped in CATEGORIES:
            a, c, changed = before['categories'][key], now['categories'][key], report['changed'].get(key, {})
            share = '%.1f' % (100 * (c['bytes'] - a['bytes']) / a['bytes']) if a['bytes'] * 100 > c['bytes'] else 'novo'
            lines.append('| %s | %d | %d | %s | %s | %s | %s | %s |' % (name, a['files'], c['files'], changed.get('added', 'n/d'), changed.get('removed', 'n/d'), share, development, shipped))
    lines += ['', '## Dentro do executável', '', '| Recurso | Arquivos | Bruto | Guardado (%s) | Alinhado |' % ESTIMATED, '| --- | ---: | ---: | ---: | ---: |']
    lines += ['| %s | %d | %s | %s | %s |' % (names[key], held['files'], _size(held['raw']), _size(held['stored']), _size(held['aligned'])) for key, held in report['embedded'].items()]
    total, earlier = sum(held['aligned'] for held in report['embedded'].values()), report['embedded_before_the_comparison']
    lines += ['| Total | %d | %s | %s | %s |' % (sum(held['files'] for held in report['embedded'].values()), _size(sum(held['raw'] for held in report['embedded'].values())), _size(sum(held['stored'] for held in report['embedded'].values())), _size(total)),
              '', 'Antes da limpeza eram %s guardados; economia de %s. O código novo é medido no executável compilado%s.' % (_size(earlier), _size(earlier - total), ', abaixo' if report['products'] else ' (%s)' % NEEDS_BUILD)]
    lines += ['', '## Programas e pacotes que foram medidos', ''] + program_rows(report['programs'])
    lines += ['', '## Executável antes e depois', '', 'A mesma configuração (RelWithDebInfo), comparada sem as informações de depuração, que não vão para o jogador.', '',
              '| Plataforma | Antes | Agora | Crescimento (%s) | Textos e imagens (%s) | Todo o resto da branch | Código (.text) |' % (CALCULATED, MEASURED), '| --- | ---: | ---: | ---: | ---: | ---: | ---: |']
    for platform, name in PLATFORMS.items():
        one, earlier, grown = report['products'].get(platform), report['program_before'].get(platform), report['growth'][platform]
        columns = [_size(held['loaded']) if held else why for held, why in ((earlier, UNAVAILABLE), (one, NEEDS_BUILD))]
        columns += [_size(grown[key]) for key in ('loaded', 'resources', 'rest', 'code')] if grown else [UNAVAILABLE, _size(one['text_bytes'] + one['picture_bytes']) if one else NEEDS_BUILD, UNAVAILABLE, UNAVAILABLE]
        lines.append('| %s | %s |' % (name, ' | '.join(columns)))
    for platform, one in report['products'].items():
        lines += ['', '%s: arquivo de %s com depuração; %d textos e listas em %s, %d imagens em %s, letras do título %s, textos do launcher %s; %d textos traduzidos, %d ligações.' % (
            PLATFORMS[platform], _size(one['bytes']), one['text_files'], _size(one['text_bytes']), one['picture_files'], _size(one['picture_bytes']), _size(one['title_bytes']), _size(one['ui_text_bytes']), one['records'], one['links'])]
    lines += ['', '%s para comparação: %s.' % (UNAVAILABLE, report['other_packages']['why']), ''] + ['- %s: %s' % (name, _size(count)) for name, count in report['other_packages']['bytes'].items()]
    made = report['pictures']
    lines += ['', '## Imagens', '', '%d pacotes antes, %d agora: %s antes, %s agora, economia de %s.' % (made['packs_before'], made['packs_after'], _size(made['before']), _size(made['after']), _size(made['before'] - made['after'])), '',
              '| Arte original mantida | Tamanho removido |', '| --- | ---: |'] + ['| `%s` | %s |' % (one['original'], _size(one['bytes'])) for one in made['removed']]
    cache = report['cache']
    lines += ['', '## Cache e memória', '', 'Cache de desenvolvimento: %d arquivos, %s; cópias de jogos: %s. Cache do jogador: nenhum.' % (cache['files'], _size(cache['bytes']), 'SIM' if cache['games'] else 'não'), '']
    lines += ['- %s, %s: textos %s bytes, imagens na memória %s bytes, imagens montadas %s, leituras %s, preparo %s ms (%s)' % (
        one['build'], one.get('RequestedLanguage'), one.get('MemoryBytes'), one.get('VisualBytesKept'), one.get('VisualsMade'), one.get('VisualReads'), one.get('PreparationTimeMs'), MEASURED) for one in report['memory']] or \
        ['Memória com o jogo aberto: %s até haver uma sessão nos logs.' % UNAVAILABLE]
    tested = report['tested_memory']
    lines += ['', 'Preparo medido pelos testes em %s, com os arquivos reais: ' % tested['run'] + '; '.join('%s: %s na memória, até %d ms' % (name, _size(one['bytes']), one['ms']) for name, one in tested['regions'].items()) + '.']
    lines += ['', '## Os %d maiores arquivos adicionados' % LARGEST, '', '| Arquivo | Tamanho | Finalidade | Formato | No executável | Comprimido |', '| --- | ---: | --- | --- | --- | ---: |']
    lines += ['| `%s` | %s | %s | %s | %s | %s |' % (one['path'], _size(one['bytes']), one['purpose'], one['format'], 'sim' if one['in_the_program'] else 'não', _size(one['compresses_to'])) for one in report['largest']]
    return '\n'.join(lines) + '\n'


def write(report, out=OUT):
    cat.write_json(Path(out) / 'ptbr-size-report.json', report, durable=False)
    cat.write_bytes(Path(out) / 'ptbr-size-report.md', as_markdown(report).encode('utf-8'), durable=False)


def main():
    one = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    one.add_argument('--out', default=str(OUT))
    one.add_argument('--built', action='store_true', help='only tell the size of the programs that are built')
    args = one.parse_args()
    if args.built:
        print('\n'.join(as_lines(programs(telemetry.stamps(LANGUAGE)), cat.read_json(LANGUAGE / 'context' / 'SIZES.json')['program_before']['windows'])))
        return 0
    out = Path(args.out)
    report = make(out=out)
    write(report, out)
    wrong = problems(report)
    print(in_ascii('\n'.join('FAIL %s' % what for what in wrong[:20])) if wrong else 'size: %s' % json.dumps({key: held['aligned'] for key, held in report['embedded'].items()}))
    return 1 if wrong else 0


if __name__ == '__main__':
    sys.exit(main())
