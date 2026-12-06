"""Fixed-source relational content importer, independent from publication/selection."""
import json
import math
import re
from collections import Counter

from knowledge import extract, require, source_roster_tables


CONTENT_VERSION = '8'
SQL_INTERFACE_VERSION = 1
# A Wiki source kind names the content roles its fixed page carries. Until 2026-11 one
# PRTS page held both; from 2026-12 covenant cards and the roster are separate pages.
WIKI_ROLES = {'wiki_html': ('cards', 'roster'),
              'wiki_covenant_html': ('cards',),
              'wiki_roster_html': ('roster',)}


def wiki_pages(sources):
    """Return (cards, roster) sources; each role has at most one page, cards exactly one."""
    pages = {}
    for source in sources:
        for role in WIKI_ROLES.get(source['kind'], ()):
            require(role not in pages, f'more than one Wiki source for {role}')
            pages[role] = source
    require('cards' in pages, 'one Wiki covenant source required')
    return pages['cards'], pages.get('roster')


def visible_effect_text(cell):
    """Exclude explicitly hidden annotations without changing archived source bytes."""
    from copy import deepcopy
    from knowledge import text_with_breaks
    cell = deepcopy(cell)
    for node in list(cell.find_all(True)):
        if node.attrs is None:  # Its hidden ancestor has already been decomposed.
            continue
        style = node.get('style', '')
        if (node.name in {'script', 'style', 'noscript'} or node.has_attr('hidden')
                or re.search(r'(?:^|;)\s*(?:display\s*:\s*none|visibility\s*:\s*hidden)\b',
                             style, re.IGNORECASE)):
            node.decompose()
    return text_with_breaks(cell)


def explicit_parameters(text):
    """Read only labelled expressions; retain semantic context for source checks."""
    text = re.sub(r'<@[^>]*>|</>', '', text)
    result = []

    def object_signature(context):
        # Keep every qualifier, parallel object and connector in the nearest
        # contiguous object phrase. A set would collapse "地面或远程" to one
        # modifier and make a narrower rule compare equal.
        aliases = {'所有': 'all', '全体': 'all', '地面': 'ground', '远程': 'ranged',
                   '普通': 'ordinary', '精锐': 'elite', '干员': 'operators'}
        connectors = {'或': 'or', '或者': 'or', '且': 'and', '并且': 'and',
                      '同时': 'and', '以及': 'and', '和': 'and', '及': 'and',
                      '、': 'and'}
        phrase, previous = [], 0
        for token in re.finditer(r'【[^】]+】|所有|全体|地面|远程|普通|精锐|干员', context):
            gap = context[previous:token.start()]
            if phrase:
                if re.fullmatch(r'(?:状态|的)*', gap):
                    pass
                elif gap in connectors:
                    phrase.append(connectors[gap])
                else:
                    phrase = []
            phrase.append(aliases.get(token[0], token[0]))
            previous = token.end()
        return tuple(phrase)

    for line_index, line in enumerate(text.splitlines()):
        # Matching is deliberately lexical, not a rule evaluator. Canonicalize
        # the two source spellings of the same threshold, and optional 的.
        def add(match, attribute, unit, expression=None, source_attribute=None):
            prefix = line[:match.start()]
            boundary = max((prefix.rfind(mark) for mark in '；;。'), default=-1) + 1
            segment = line[boundary:match.end()]
            conditions = re.findall(r'<([^<>]+)>', segment)
            condition = conditions[-1] if conditions else ''
            condition = re.sub(r'\s+|的', '', condition).replace('到达', '达到')
            # Commas elaborate the same assertion; semicolons start another.
            # Retain subjects and triggers before commas, but do not inherit
            # them from a preceding independent statement.
            context = re.sub(r'\s+', '', re.sub(r'<[^<>]*>', '', prefix[boundary:]))
            events = []
            position = 0
            event_pattern = re.compile(
                r'技能结束时|技能开始时|开启技能时|被击倒时|部署时|'
                r'(造成|受到|承受)(物理|法术|真实)?伤害时')
            for event in event_pattern.finditer(context):
                clause = context[position:event.start()]
                joins = re.findall(r'或者|并且|同时|以及|且|或', re.sub(r'【[^】]*】', '', clause))
                joins = tuple('or' if value in ('或','或者') else 'and' for value in joins)
                if event.group(1):
                    direction = 'received' if event.group(1) in ('受到', '承受') else 'dealt'
                    event_name = ('damage', direction, event.group(2) or 'unspecified')
                else:
                    event_name = event[0]
                events.append((event_name, object_signature(clause), joins))
                position = event.end()
            effect_context = context[position:]
            subject = object_signature(effect_context)
            state = tuple(value for value in subject if value in ('elite', 'ordinary'))
            damage = attribute in ('damage_ratio', 'physical_damage', 'arts_damage', 'true_damage')
            suffix = re.sub(r'\s+', '', line[match.end():])
            if attribute == '攻击力' and re.match(r'攻击力的(?:物理|法术|真实)?伤害', suffix):
                damage = True
            effect_suffix = re.split(r'[，,；;。<]', suffix)[0]
            kinds = re.findall(r'(物理|法术|真实)伤害', effect_context + effect_suffix) if damage else []
            kind = kinds[0] if kinds else ''
            # A damage predicate can occur in the trigger ("受到伤害时"),
            # while the measured effect has another direction ("反弹").
            directions = re.findall(r'造成|受到|承受', effect_context) if damage else []
            direction = ('received' if directions[-1] in ('受到', '承受') else 'dealt') if directions else ''
            if damage and direction == 'received' and attribute in ('physical_damage', 'arts_damage', 'true_damage'):
                attribute += '_taken'
            value = expression if expression is not None else match[1]
            numeric = float(value) if re.fullmatch(r'[+\-]?\d+(?:\.\d+)?', value) else None
            result.append(dict(line=line_index, start=match.start(), attribute=source_attribute if source_attribute is not None else attribute,
                               unit=unit, expression=value, numeric=numeric,
                               signature=(condition, tuple(events), subject, state,
                                          attribute, kind, direction, unit, value)))

        for match in re.finditer(r'([+\-]?(?:\([^()\n]*\d[^()\n]*\)|\d+(?:\.\d+)?))\s*%', line):
            prefix = re.split(r'[，,；;]', line[:match.start()])[-1]
            prefix_compact = re.sub(r'\s+', '', prefix)
            # The nearest named attribute is enough to distinguish explicit
            # stat assertions without treating arbitrary blackboard keys as stats.
            attributes = re.findall(r'攻击力|生命值|技力消耗|移动速度|法术抗性|防御力|伤害|脆弱', prefix)
            suffix_attributes = re.findall(r'攻击力|生命值|技力消耗|移动速度|法术抗性|防御力|伤害|脆弱', line[match.end():])
            attribute = attributes[-1] if attributes else (suffix_attributes[0] if suffix_attributes else prefix.strip())
            suffix = re.sub(r'\s+', '', line[match.end():])
            if re.match(r'(?:的)?概率', suffix):
                attribute = 'trigger_probability'
            elif re.match(r'(?:的)?(?:法术|物理|真实)?伤害', suffix):
                attribute = 'damage_ratio'
            elif re.search(r'(?:法术|物理|真实)?伤害(?:提高|提升|降低|减少|增加)?$',
                           prefix_compact):
                attribute = 'damage_ratio'
            # "造成300%攻击力的伤害" is an attack-ratio assertion.
            if suffix.startswith('攻击力'):
                attribute = '攻击力'
            if suffix.lstrip('的').startswith('脆弱'):
                attribute = '脆弱'
            add(match, attribute, 'percent', source_attribute=line[:match.start()].strip())
        for match in re.finditer(r'回复([0-9]+(?:\.[0-9]+)?)点技力', line):
            add(match, 'sp_recovery', 'skill_point')
        for match in re.finditer(r'(?:初始)?技力([+\-][0-9]+(?:\.[0-9]+)?)(?![0-9.%])', line):
            add(match, 'initial_sp' if match[0].startswith('初始') else 'sp_change', 'skill_point')
        for match in re.finditer(r'(?:攻击速度|攻速)([+\-](?:\([^()\n]*\d[^()\n]*\)|[0-9]+(?:\.[0-9]+)?))(?![0-9.%])', line):
            add(match, 'attack_speed_change', 'attack_speed')
        for match in re.finditer(r'([0-9]+(?:\.[0-9]+)?)\s*点\s*(物理|法术|真实)\s*伤害', line):
            add(match, {'物理': 'physical_damage', '法术': 'arts_damage',
                        '真实': 'true_damage'}[match[2]], 'damage')
        for match in re.finditer(r'获得(?:一次)?([0-9]+(?:\.[0-9]+)?)资金', line):
            add(match, 'funds_gain', 'fund')
        for match in re.finditer(r'(?:额外)?永久([+\-][0-9]+(?:\.[0-9]+)?)资金', line):
            add(match, 'purchase_price_change', 'fund')
        for match in re.finditer(r'<(?:首次)?(?:达到|到达)([1-9][0-9]*)层>', line):
            add(match, 'covenant_layer_threshold', 'covenant_layer')
        for match in re.finditer(r'<每叠加([1-9][0-9]*)层>', line):
            add(match, 'covenant_layer_interval', 'covenant_layer')
        for match in re.finditer(r'<在场([1-9][0-9]*)名精锐状态的干员>', line):
            add(match, 'eligible_elite_count', 'operator')
    return sorted(result, key=lambda parameter: (parameter['line'], parameter['start']))


def validate_explicit_parameters(covenant_id, summary, effect):
    asserted = Counter(p['signature'] for p in explicit_parameters(summary))
    observed = Counter(p['signature'] for p in explicit_parameters(effect))
    require(not (asserted - observed),
            f'{covenant_id}: conflicting explicit percentage or parameter context between JSON and Wiki')


def validate_source_memberships(season, selected_bonds):
    """Visit declared edges even when there are no selected operator rows."""
    forms = season['charChessDataDict']
    bonds = season['bondInfoDict']
    selected_bonds = set(selected_bonds)
    for covenant_id in selected_bonds:
        members = bonds[covenant_id]['chessIdList']
        require(type(members) is list and len(members) == len(set(members)),
                f'{covenant_id}: missing or duplicate structured member list')
        require(all(form_id in forms for form_id in members),
                f'{covenant_id}: membership references nonexistent form')
        require(all(covenant_id in forms[form_id]['bondIds'] for form_id in members),
                f'{covenant_id}: membership conflict in structured source')
    for form_id, form in forms.items():
        members = form.get('bondIds', [])
        require(type(members) is list, f'{form_id}: invalid structured membership')
        relevant = [covenant_id for covenant_id in members if covenant_id in selected_bonds]
        require(len(relevant) == len(set(relevant)), f'{form_id}: duplicate structured membership')
        require(all(form_id in bonds[covenant_id]['chessIdList'] for covenant_id in relevant),
                f'{form_id}: reverse membership conflict in structured source')


def source_json(raw):
    def unique_pairs(pairs):
        result = {}
        for key, value in pairs:
            require(key not in result, f'duplicate JSON key: {key}')
            result[key] = value
        return result
    return json.loads(raw.decode('utf-8'), object_pairs_hook=unique_pairs)


def create_content(connection, bundle, materials):
    """Import declared covenants and forms; fail closed on conflicting fixed sources."""
    connection.executescript('''
        CREATE TABLE covenants (
            covenant_id TEXT PRIMARY KEY, name TEXT NOT NULL UNIQUE,
            activation_count INTEGER NOT NULL CHECK(activation_count > 0),
            effect_source_text TEXT NOT NULL CHECK(length(effect_source_text)>0),
            source_description TEXT NOT NULL CHECK(length(source_description)>0));
        CREATE TABLE covenant_conditions (
            covenant_id TEXT PRIMARY KEY REFERENCES covenants,
            activation_condition TEXT NOT NULL, activation_template TEXT NOT NULL);
        CREATE TABLE covenant_condition_parameters (
            covenant_id TEXT NOT NULL REFERENCES covenants,
            parameter_index INTEGER NOT NULL CHECK(parameter_index>=0),
            source_value TEXT NOT NULL,
            PRIMARY KEY(covenant_id, parameter_index));
        CREATE TABLE covenant_sources (
            covenant_id TEXT NOT NULL REFERENCES covenants,
            source_id TEXT NOT NULL REFERENCES sources,
            locator TEXT NOT NULL,
            role TEXT NOT NULL,
            PRIMARY KEY(covenant_id, source_id, role));
    ''')
    by_kind = {}
    for source in bundle['sources']:
        by_kind.setdefault(source['kind'], []).append(source)
    require(len(by_kind.get('activity_json', [])) == 1, 'one activity_json source required')
    wiki, roster = wiki_pages(bundle['sources'])
    activity = by_kind['activity_json'][0]
    data = source_json(materials[activity['source_id']])
    applicability = bundle['applicability']
    season = data['activity']['AUTOCHESS'][applicability['season']][applicability['sequence']]
    bonds = season['bondInfoDict']
    ids = bundle['coverage']['covenant_ids']
    selected = []
    for covenant_id in ids:
        bond = bonds[covenant_id]
        if 'chessIdList' in bond:
            require(type(bond['chessIdList']) is list, f'{covenant_id}: invalid structured member list')
        require(bond['bondId'] == covenant_id, f'{covenant_id}: inconsistent source identity')
        require(type(bond['name']) is str and bool(bond['name'].strip()), 'invalid covenant name')
        selected.append(bond['name'])
    records = covenant_records(materials[wiki['source_id']], selected, bonds)
    for covenant_id in ids:
        bond = bonds[covenant_id]
        record = records[bond['name']]
        require(type(bond['activeCount']) is int and
                bond['activeCount'] == record['activation_count'],
                f'{covenant_id}: conflicting activation count')
        for field in ('activeCondition', 'activeConditionTemplate'):
            require(type(bond[field]) is str and bool(bond[field]), f'{covenant_id}: missing {field}')
        params = bond['activeParamList']
        require(type(params) is list and all(type(p) is str for p in params), 'invalid source parameters')
        require(type(bond['desc']) is str and bool(bond['desc'].strip()), 'source description required')
        validate_explicit_parameters(covenant_id, bond['desc'], record['effect_source_text'])
        connection.execute('INSERT INTO covenants VALUES (?,?,?,?,?)',
                           (covenant_id, record['name'], record['activation_count'],
                            record['effect_source_text'], bond['desc']))
        connection.execute('INSERT INTO covenant_conditions VALUES (?,?,?)',
                           (covenant_id, bond['activeCondition'], bond['activeConditionTemplate']))
        connection.executemany('INSERT INTO covenant_condition_parameters VALUES (?,?,?)',
                               [(covenant_id, index, value) for index, value in enumerate(params)])
        locator = record['locator']
        connection.execute('INSERT INTO covenant_sources VALUES (?,?,?,?)',
                           (covenant_id, wiki['source_id'],
                            f"table[{locator['table_index_1based']}]/tr[2]/td[1]", 'complete_effect_text'))
        connection.execute('INSERT INTO covenant_sources VALUES (?,?,?,?)',
                           (covenant_id, activity['source_id'],
                            f"activity.AUTOCHESS.{applicability['season']}.{applicability['sequence']}.bondInfoDict.{covenant_id}",
                            'identity_and_activation'))
    create_operators(connection, bundle, materials, by_kind, season, activity, wiki, roster)
    create_complete_content(connection, bundle, materials, by_kind, season, activity, wiki, roster)


def create_operators(connection, bundle, materials, by_kind, season, activity, wiki, roster):
    """Import selected source identities, following only explicit upgrade links."""
    connection.executescript('''
        CREATE TABLE operators (
            operator_id TEXT PRIMARY KEY, name TEXT NOT NULL,
            source_namespace TEXT NOT NULL, source_scope TEXT NOT NULL,
            source_character_id TEXT NOT NULL, source_template_id TEXT,
            UNIQUE(source_namespace, source_scope, operator_id));
        CREATE TABLE operator_form_records (
            form_id TEXT PRIMARY KEY, operator_id TEXT NOT NULL REFERENCES operators,
            form_state TEXT NOT NULL CHECK(form_state IN ('ordinary','elite')),
            source_namespace TEXT NOT NULL, source_scope TEXT NOT NULL,
            description TEXT NOT NULL, UNIQUE(operator_id, form_state));
        CREATE VIEW operator_forms AS SELECT f.*, o.name FROM operator_form_records f
            JOIN operators o USING(operator_id);
        CREATE TABLE form_memberships (
            form_id TEXT NOT NULL REFERENCES operator_form_records,
            covenant_id TEXT NOT NULL REFERENCES covenants, PRIMARY KEY(form_id,covenant_id));
        CREATE TABLE traits (
            trait_id TEXT PRIMARY KEY, description TEXT, garrison_description TEXT,
            event_type TEXT NOT NULL, effect_type TEXT NOT NULL,
            source_namespace TEXT NOT NULL, source_scope TEXT NOT NULL);
        CREATE TABLE form_traits (
            form_id TEXT NOT NULL REFERENCES operator_form_records,
            trait_id TEXT NOT NULL REFERENCES traits, trait_index INTEGER NOT NULL,
            PRIMARY KEY(form_id,trait_id), UNIQUE(form_id,trait_index));
        CREATE TABLE trait_parameters (
            trait_id TEXT NOT NULL REFERENCES traits, parameter_index INTEGER NOT NULL,
            parameter_key TEXT NOT NULL, source_value REAL, source_value_text TEXT,
            semantic_status TEXT NOT NULL CHECK(semantic_status='unknown'), unit TEXT,
            PRIMARY KEY(trait_id,parameter_index), UNIQUE(trait_id,parameter_key));
        CREATE TABLE form_covenant_gains (
            form_id TEXT NOT NULL, trait_id TEXT NOT NULL, target_rule TEXT,
            condition_source_text TEXT, mapping_status TEXT NOT NULL,
            PRIMARY KEY(form_id,trait_id), FOREIGN KEY(form_id,trait_id) REFERENCES form_traits);
        CREATE TABLE gain_targets (
            form_id TEXT NOT NULL, trait_id TEXT NOT NULL,
            covenant_id TEXT NOT NULL REFERENCES covenants,
            PRIMARY KEY(form_id,trait_id,covenant_id),
            FOREIGN KEY(form_id,trait_id) REFERENCES form_covenant_gains);
        CREATE TABLE operator_sources (
            operator_id TEXT NOT NULL REFERENCES operators, source_id TEXT NOT NULL REFERENCES sources,
            locator TEXT NOT NULL, role TEXT NOT NULL, PRIMARY KEY(operator_id,source_id,role));
        CREATE TABLE form_sources (
            form_id TEXT NOT NULL REFERENCES operator_form_records, source_id TEXT NOT NULL REFERENCES sources,
            locator TEXT NOT NULL, role TEXT NOT NULL, PRIMARY KEY(form_id,source_id,role));
        CREATE TABLE trait_sources (
            trait_id TEXT NOT NULL REFERENCES traits, source_id TEXT NOT NULL REFERENCES sources,
            locator TEXT NOT NULL, role TEXT NOT NULL, PRIMARY KEY(trait_id,source_id,role));
        CREATE TABLE operator_wiki_traits (
            operator_id TEXT NOT NULL REFERENCES operators, segment_index INTEGER NOT NULL,
            type_source_text TEXT NOT NULL, source_text TEXT NOT NULL,
            source_id TEXT NOT NULL REFERENCES sources, locator TEXT NOT NULL,
            PRIMARY KEY(operator_id,segment_index));
    ''')
    ids = bundle['coverage'].get('operator_ids', [])
    require(type(ids) is list and all(type(i) is str and bool(i.strip()) for i in ids)
            and len(ids) == len(set(ids)), 'unique operator_ids required')
    if ids or bundle['coverage']['scope'] == 'complete':
        validate_source_memberships(season, bundle['coverage']['covenant_ids'])
    if not ids:
        return
    require(roster is not None, 'one Wiki roster source required for operators')
    require(len(by_kind.get('character_json', [])) == 1, 'one character_json source required')
    chars_source = by_kind['character_json'][0]
    characters = source_json(materials[chars_source['source_id']])
    patch_sources = by_kind.get('char_patch_json', [])
    require(len(patch_sources) <= 1, 'at most one char_patch_json source required')
    patches = source_json(materials[patch_sources[0]['source_id']])['patchChars'] if patch_sources else {}
    app = bundle['applicability']
    scope = f"{app['season']}/{app['sequence']}"
    prefix = f"activity.AUTOCHESS.{app['season']}.{app['sequence']}"
    forms = season['charChessDataDict']
    shops = season['charShopChessDatas']
    bonds = season['bondInfoDict']
    selected_bonds = set(bundle['coverage']['covenant_ids'])
    selections = []
    for operator_id in ids:
        ordinary = [(key, shop) for key, shop in shops.items()
                    if (shop.get('tmplId') or shop['charId']) == operator_id
                    and key in forms and forms[key]['isGolden'] is False]
        require(len(ordinary) == 1, f'{operator_id}: expected unique ordinary form')
        form_id, shop = ordinary[0]
        require(shop['chessId'] == form_id, f'{operator_id}: conflicting shop identity')
        template = shop.get('tmplId')
        source = patch_sources[0] if template and patch_sources else chars_source
        record = patches[operator_id] if template else characters[operator_id]
        name = record['name']
        require(type(name) is str and bool(name.strip()), f'{operator_id}: missing name')
        selections.append((operator_id, form_id, shop, source, name))
    # Check both directions of the Wiki relation, then compare that relation with
    # the structured ordinary form below. Rule-only cards have no enumerated
    # member row and must not be interpreted as an empty membership assertion.
    enumerated = [bonds[key]['name'] for key in selected_bonds
                  if not is_rule_only_covenant(bonds[key])]
    wiki_covenants, wiki_operators = extract(materials[wiki['source_id']],
        {'covenants': enumerated, 'operators': [s[4] for s in selections]},
        None if roster is wiki else materials[roster['source_id']])
    if bundle['coverage']['scope'] == 'complete':
        from bs4 import BeautifulSoup
        tables = BeautifulSoup(materials[wiki['source_id']].decode('utf-8'), 'html.parser').find_all('table')
        for name, record in wiki_covenants.items():
            table = tables[record['locator']['table_index_1based'] - 1]
            member_row = table.find('tbody', recursive=False).find_all('tr', recursive=False)[2]
            declared = [a['title'] for a in member_row.find_all('a', title=True)]
            require(set(declared) == {m['name'] for m in record['members']},
                    f'{name}: unexpected Wiki covenant card member')
    for operator_id, ordinary_id, shop, name_source, name in selections:
        connection.execute('INSERT INTO operators VALUES (?,?,?,?,?,?)', (operator_id, name,
            'prts.char_patch_table.patchChars' if shop.get('tmplId') else 'prts.character_table',
            scope, shop['charId'], shop.get('tmplId')))
        connection.execute('INSERT INTO operator_sources VALUES (?,?,?,?)',
            (operator_id, name_source['source_id'],
             f"patchChars.{operator_id}" if shop.get('tmplId') else operator_id, 'identity_and_name'))
        elite_id = forms[ordinary_id]['upgradeChessId']
        require(type(elite_id) is str and elite_id in forms and elite_id != ordinary_id,
                f'{operator_id}: broken upgrade identity')
        require('goldenChessId' not in shop or shop['goldenChessId'] == elite_id,
                f'{operator_id}: upgrade identity conflict')
        wiki_record = wiki_operators[name]
        locator = wiki_record['locator']
        wiki_locator = f"table[{locator['table_index_1based']}]/tr[{locator['row_1based']}]"
        connection.execute('INSERT INTO operator_sources VALUES (?,?,?,?)',
                           (operator_id, roster['source_id'], wiki_locator, 'roster_and_trait_text'))
        for segment in wiki_record['trait']['segments']:
            connection.execute('INSERT INTO operator_wiki_traits VALUES (?,?,?,?,?,?)',
                (operator_id, segment['index_1based'], wiki_record['trait']['type_source_text'],
                 segment['source_text'], roster['source_id'], wiki_locator + '/td[3]'))
        for form_id, state in [(ordinary_id, 'ordinary'), (elite_id, 'elite')]:
            form = forms[form_id]
            require(form['chessId'] == form_id and type(form['isGolden']) is bool
                    and form['isGolden'] == (state == 'elite'), f'{operator_id}: conflicting form state')
            require(type(form['desc']) is str and bool(form['desc'].strip()), f'{form_id}: missing trait text')
            connection.execute('INSERT INTO operator_form_records VALUES (?,?,?,?,?,?)',
                (form_id, operator_id, state, 'prts.activity_table.charChessDataDict', scope, form['desc']))
            connection.execute('INSERT INTO form_sources VALUES (?,?,?,?)',
                (form_id, activity['source_id'], f'{prefix}.charChessDataDict.{form_id}', 'form_and_relations'))
            members = form['bondIds']
            require(type(members) is list and len(members) == len(set(members)), f'{form_id}: duplicate membership')
            require(all(b in bonds and b in selected_bonds for b in members), f'{form_id}: uncollected membership target')
            reverse = {key for key, bond in bonds.items() if form_id in bond['chessIdList']}
            require(reverse == set(members), f'{form_id}: membership conflict in structured source')
            if state == 'ordinary':
                wiki_members = {m['name'] for m in wiki_record['memberships']}
                require(wiki_members == {bonds[b]['name'] for b in members}, f'{name}: Wiki membership conflict')
            connection.executemany('INSERT INTO form_memberships VALUES (?,?)', [(form_id, b) for b in members])
            trait_ids = form['garrisonIds']
            require(type(trait_ids) is list and bool(trait_ids) and len(trait_ids) == len(set(trait_ids)),
                    f'{form_id}: missing or duplicate trait')
            for index, trait_id in enumerate(trait_ids):
                trait = season['garrisonDataDict'][trait_id]
                if not connection.execute('SELECT 1 FROM traits WHERE trait_id=?', (trait_id,)).fetchone():
                    for key in ('description', 'garrisonDesc', 'eventType', 'effectType'):
                        require((key in ('description', 'garrisonDesc') and trait[key] is None) or
                                (type(trait[key]) is str and bool(trait[key].strip())), f'{trait_id}: missing {key}')
                    connection.execute('INSERT INTO traits VALUES (?,?,?,?,?,?,?)',
                        (trait_id, trait['description'], trait['garrisonDesc'], trait['eventType'],
                         trait['effectType'], 'prts.activity_table.garrisonDataDict', scope))
                    connection.execute('INSERT INTO trait_sources VALUES (?,?,?,?)',
                        (trait_id, activity['source_id'], f'{prefix}.garrisonDataDict.{trait_id}', 'trait_and_parameters'))
                    require(type(trait['blackboard']) is list, f'{trait_id}: invalid blackboard')
                    for parameter_index, parameter in enumerate(trait['blackboard']):
                        require(type(parameter['key']) is str and bool(parameter['key']), f'{trait_id}: missing parameter key')
                        value, value_text = parameter['value'], parameter['valueStr']
                        require(value is None or (type(value) in (int, float) and math.isfinite(value)), f'{trait_id}: invalid numeric parameter')
                        require(value_text is None or type(value_text) is str, f'{trait_id}: invalid text parameter')
                        connection.execute('INSERT INTO trait_parameters VALUES (?,?,?,?,?,?,?)',
                            (trait_id, parameter_index, parameter['key'], value, value_text, 'unknown', None))
                connection.execute('INSERT INTO form_traits VALUES (?,?,?)', (form_id, trait_id, index))
                if trait['effectType'] == 'ADD_BOND':
                    params = {p['key']: p for p in trait['blackboard']}
                    rule = params.get('bond_type', {}).get('valueStr')
                    explicit = params.get('bond_id', {}).get('valueStr')
                    targets = explicit.split(',') if rule == 'bond_by_id' and explicit else []
                    require(len(targets) == len(set(targets)) and all(t in selected_bonds for t in targets),
                            f'{trait_id}: missing or duplicate gain target')
                    connection.execute('INSERT INTO form_covenant_gains VALUES (?,?,?,?,?)',
                        (form_id, trait_id, rule, trait['description'], 'explicit_targets' if targets else ('rule_target' if rule == 'bond_self' else 'unknown')))
                    connection.executemany('INSERT INTO gain_targets VALUES (?,?,?)',
                                           [(form_id, trait_id, target) for target in targets])


def is_rule_only_covenant(bond):
    return (bond['activeCondition'] == 'BOARD_ALL_CHESS'
            and bond['activeConditionTemplate'] == 'count_threshold_upward_golden'
            and bond.get('chessIdList') == [])


def wiki_covenant_names(soup):
    """Census card headings by their activation label, including rule-only cards."""
    names = []
    for table in soup.find_all('table'):
        body = table.find('tbody', recursive=False)
        if body is None:
            continue
        rows = body.find_all('tr', recursive=False)
        if not rows or '激活所需人数' not in rows[0].get_text():
            continue
        # Nested decorative tables are not covenant cards. A card's own first
        # row must contain its heading and activation count.
        headings = [b for b in rows[0].find_all('b')
                    if b.find_parent('table') is table and b.get_text(strip=True)
                    and not b.get_text(strip=True).isdigit()]
        require(len(headings) == 1, 'ambiguous Wiki covenant card heading')
        names.append(headings[0].get_text(strip=True))
    require(len(names) == len(set(names)), 'duplicate Wiki covenant card')
    return set(names)


def covenant_records(raw, selected, bonds):
    """Retain the legacy strict parser except the source-declared rule-only card."""
    from bs4 import BeautifulSoup
    from knowledge import text_with_breaks
    special = {b['name'] for b in bonds.values() if is_rule_only_covenant(b)}
    records = extract(raw, {'covenants': [name for name in selected if name not in special]}) if set(selected)-special else {}
    soup = BeautifulSoup(raw.decode('utf-8'), 'html.parser')
    positions = {id(table): index for index, table in enumerate(soup.find_all('table'), 1)}
    tables = soup.find_all('table')
    for record in records.values():
        table = tables[record['locator']['table_index_1based'] - 1]
        cell = table.find('tbody', recursive=False).find_all('tr', recursive=False)[1].find_all('td', recursive=False)[0]
        record['effect_source_text'] = visible_effect_text(cell)
    import re
    for name in set(selected) & special:
        headings = [b for b in soup.find_all('b') if b.get_text(strip=True) == name]
        require(len(headings) == 1, f'{name}: expected one covenant heading')
        table = headings[0].find_parent('table')
        rows = table.find('tbody', recursive=False).find_all('tr', recursive=False)
        require(len(rows) == 2, f'{name}: unexpected rule-only covenant structure')
        count = re.fullmatch(re.escape(name)+r'\s*激活所需人数\s*([1-9][0-9]*)', rows[0].get_text(' ', strip=True))
        require(count is not None, f'{name}: invalid activation count')
        cells = rows[1].find_all('td', recursive=False)
        require(len(cells) == 1, f'{name}: missing rule-only effect cell')
        effect = visible_effect_text(cells[0])
        require(bool(effect), f'{name}: empty effect')
        records[name] = dict(name=name, activation_count=int(count[1]), effect_source_text=effect,
                             locator={'table_index_1based': positions[id(table)]})
    return records


def create_complete_content(connection, bundle, materials, by_kind, season, activity, wiki, roster):
    """Public resources, contextual effects and independently bounded source coverage."""
    import re
    from bs4 import BeautifulSoup
    from knowledge import text_with_breaks
    connection.executescript('''
        CREATE TABLE covenant_applicability (
            covenant_id TEXT PRIMARY KEY REFERENCES covenants,
            membership_mode TEXT NOT NULL CHECK(membership_mode IN ('enumerated','rule')),
            eligible_form_state TEXT, rule_source_text TEXT NOT NULL,
            source_id TEXT NOT NULL REFERENCES sources, locator TEXT NOT NULL);
        CREATE TABLE covenant_effect_clauses (
            covenant_id TEXT NOT NULL REFERENCES covenants, clause_index INTEGER NOT NULL,
            source_text TEXT NOT NULL, source_id TEXT NOT NULL REFERENCES sources, locator TEXT NOT NULL,
            PRIMARY KEY(covenant_id,clause_index));
        CREATE TABLE effect_parameters (
            covenant_id TEXT NOT NULL, clause_index INTEGER NOT NULL, parameter_index INTEGER NOT NULL,
            attribute TEXT NOT NULL, numeric_value REAL, expression TEXT NOT NULL, unit TEXT NOT NULL,
            condition_source_text TEXT NOT NULL, semantic_status TEXT NOT NULL,
            PRIMARY KEY(covenant_id,clause_index,parameter_index),
            FOREIGN KEY(covenant_id,clause_index) REFERENCES covenant_effect_clauses);
        CREATE TABLE trait_confirmed_parameters (
            trait_id TEXT NOT NULL REFERENCES traits, parameter_key TEXT NOT NULL,
            numeric_value REAL NOT NULL, unit TEXT NOT NULL, condition_source_text TEXT NOT NULL,
            semantic_status TEXT NOT NULL CHECK(semantic_status='text_and_source_confirmed'),
            PRIMARY KEY(trait_id,parameter_key));
        CREATE TABLE resources (
            resource_id TEXT PRIMARY KEY, resource_kind TEXT NOT NULL,
            covenant_id TEXT REFERENCES covenants, operator_id TEXT REFERENCES operators,
            resource_namespace TEXT NOT NULL, resource_source_id TEXT NOT NULL,
            url TEXT NOT NULL, srcset TEXT, source_id TEXT NOT NULL REFERENCES sources,
            locator TEXT NOT NULL, mapping_basis TEXT NOT NULL,
            CHECK((covenant_id IS NULL) != (operator_id IS NULL)));
    ''')
    soup = BeautifulSoup(materials[wiki['source_id']].decode('utf-8'), 'html.parser')
    positions = {id(table): i for i, table in enumerate(soup.find_all('table'), 1)}
    if roster is None or roster is wiki:
        roster_soup, roster_positions = soup, positions
    else:
        roster_soup = BeautifulSoup(materials[roster['source_id']].decode('utf-8'), 'html.parser')
        roster_positions = {id(table): i for i, table in enumerate(roster_soup.find_all('table'), 1)}
    for trait_id, description in connection.execute('SELECT trait_id,description FROM traits').fetchall():
        if description is None:
            continue
        plain = re.sub(r'<@[^>]*>|</>', '', description)
        for parameter_key, value in connection.execute('SELECT parameter_key,source_value FROM trait_parameters WHERE trait_id=?', (trait_id,)):
            if value is None or value < 0 or int(value) != value:
                continue
            literal = str(int(value))
            unit = None
            if parameter_key == 'bond_add_count' and re.search(r'层数\+'+literal+r'(?![0-9])', plain):
                unit = 'covenant_layer'
            elif parameter_key == 'max_add_count_per_battle':
                if re.search(r'每回合至多叠加'+literal+r'层', plain):
                    unit = 'covenant_layer_per_round'
                elif re.search(r'每场战斗至多叠加'+literal+r'层', plain):
                    unit = 'covenant_layer_per_battle'
            if unit:
                connection.execute('INSERT INTO trait_confirmed_parameters VALUES (?,?,?,?,?,?)',
                    (trait_id, parameter_key, value, unit, description, 'text_and_source_confirmed'))
    complete = bundle['coverage']['scope'] == 'complete'
    ids = set(bundle['coverage']['covenant_ids'])
    if complete:
        require(ids == set(season['bondInfoDict']), 'coverage gap: covenant_ids differ from season bondInfoDict')
        require(wiki_covenant_names(soup) == {b['name'] for b in season['bondInfoDict'].values()},
                'coverage gap: Wiki and structured covenant identities differ')
    for covenant_id in sorted(ids):
        bond = season['bondInfoDict'][covenant_id]
        headings = [b for b in soup.find_all('b') if b.get_text(strip=True) == bond['name']]
        require(len(headings) == 1, f'{covenant_id}: ambiguous Wiki heading')
        table = headings[0].find_parent('table')
        rows = table.find('tbody', recursive=False).find_all('tr', recursive=False)
        locator = f'table[{positions[id(table)]}]'
        rule = (bond['activeCondition'] == 'BOARD_ALL_CHESS'
                and bond['activeConditionTemplate'] == 'count_threshold_upward_golden')
        require(not rule or bond.get('chessIdList') == [],
                f'{covenant_id}: rule-only applicability conflicts with enumerated members')
        rule = is_rule_only_covenant(bond)
        connection.execute('INSERT INTO covenant_applicability VALUES (?,?,?,?,?,?)',
            (covenant_id, 'rule' if rule else 'enumerated', 'elite' if rule else None,
             bond['desc'], activity['source_id'], f'bondInfoDict.{covenant_id}'))
        effect = connection.execute('SELECT effect_source_text FROM covenants WHERE covenant_id=?', (covenant_id,)).fetchone()[0]
        parameters_by_line = {}
        for parameter in explicit_parameters(effect):
            parameters_by_line.setdefault(parameter['line'], []).append(parameter)
        # Lines preserve source grouping. Parameters below always carry the entire effect
        # as context; they cannot be read as unconditional buffs.
        for index, clause in enumerate(effect.splitlines()):
            connection.execute('INSERT INTO covenant_effect_clauses VALUES (?,?,?,?,?)',
                (covenant_id, index, clause, wiki['source_id'], locator+'/tr[2]/td[1]'))
            for number, parameter in enumerate(parameters_by_line.get(index, [])):
                semantic_status = ('explicit_source_condition' if parameter['unit'] in
                                   ('covenant_layer', 'operator') else
                                   ('explicit_source_expression' if parameter['unit'] == 'percent'
                                    else 'explicit_source_literal'))
                connection.execute('INSERT INTO effect_parameters VALUES (?,?,?,?,?,?,?,?,?)',
                    (covenant_id, index, number, parameter['attribute'], parameter['numeric'],
                     parameter['expression'], parameter['unit'], effect, semantic_status))
        img = rows[0].find('img')
        if img is not None and img.get('src'):
            icon_id = bond.get('iconId')
            require(type(icon_id) is str and bool(icon_id), f'{covenant_id}: missing source iconId')
            connection.execute('INSERT INTO resources VALUES (?,?,?,?,?,?,?,?,?,?,?)',
                ('covenant:'+covenant_id, 'covenant_icon', covenant_id, None,
                 'prts.activity_table.bondInfoDict.iconId', icon_id, img['src'], img.get('srcset'),
                 wiki['source_id'], locator+'/tr[1]//img', 'unique covenant heading; explicit structured iconId'))
        else:
            require(not complete, f'{covenant_id}: coverage gap: missing Wiki covenant icon URL')
    for operator_id, name, namespace in connection.execute('SELECT operator_id,name,source_namespace FROM operators').fetchall():
        candidates = {}
        for a in roster_soup.find_all('a', title=name):
            row = a.find_parent('tr')
            if row is None:
                continue
            cells = row.find_all('td', recursive=False)
            if len(cells) == 3 and a in cells[0].find_all('a'):
                img = cells[0].find('img', id='charicon')
                if img is not None and img.get('src'):
                    candidates[id(row)] = (row, img)
        require(len(candidates) <= 1, f'{operator_id}: conflicting portrait rows')
        if not candidates:
            require(not complete, f'{operator_id}: coverage gap: missing Wiki portrait URL')
            continue
        row, img = next(iter(candidates.values()))
        table = row.find_parent('table')
        basis = 'unique roster anchor title; URL is a Wiki resource, not a game identity'
        connection.execute('INSERT INTO resources VALUES (?,?,?,?,?,?,?,?,?,?,?)',
            ('operator:'+operator_id, 'operator_portrait', None, operator_id, namespace,
             operator_id, img['src'], img.get('srcset'), roster['source_id'],
             f'table[{roster_positions[id(table)]}]//a[@title={name!r}]//img[@id=charicon]', basis))
    if not complete:
        return
    # Full roster derives from source identities, not a hard-coded capacity or manifest assertion.
    expected = set()
    for form_id, form in season['charChessDataDict'].items():
        if 'diy' in form_id or not form.get('upgradeChessId'):
            continue
        shop = season['charShopChessDatas'][form_id]
        operator_id = shop.get('tmplId') or shop['charId']
        if shop.get('isHidden') and operator_id not in {'char_616_pithst', 'char_618_acrbot'}:
            continue
        require(operator_id not in expected, f'{operator_id}: duplicate source ordinary identity')
        expected.add(operator_id)
    declared = bundle['coverage'].get('operator_ids', [])
    require(set(declared) == expected, 'coverage gap: operator_ids differ from applicable source roster')
    expected_members = {(form_id, covenant_id) for covenant_id in ids
                        for form_id in season['bondInfoDict'][covenant_id]['chessIdList']}
    actual_members = set(connection.execute('SELECT form_id,covenant_id FROM form_memberships'))
    require(actual_members == expected_members,
            'coverage gap: source membership includes an uncollected form or edge')
    # Wiki roster identities must match exactly, preventing a hidden unexpected row.
    wiki_names = set()
    require(roster is not None, 'coverage gap: missing Wiki roster source')
    roster_tables = [table for table, _ in source_roster_tables(roster_soup)]
    for row in [row for table in roster_tables
                for row in table.find_all('tr') if row.find_parent('table') is table]:
        cells = row.find_all('td', recursive=False)
        if len(cells) == 3 and cells[0].find('img', id='charicon'):
            anchor = cells[0].find('a', title=True)
            require(anchor is not None, 'missing Wiki roster identity')
            require(anchor['title'] not in wiki_names, 'duplicate Wiki roster identity')
            wiki_names.add(anchor['title'])
    actual_names = {row[0] for row in connection.execute('SELECT name FROM operators')}
    require(wiki_names == actual_names, 'coverage gap: Wiki and structured roster identities differ')
    require(connection.execute('SELECT COUNT(*) FROM resources').fetchone()[0] == len(ids)+len(expected),
            'coverage gap: resource indexes')
    for field in ('covenants_complete', 'operators_complete', 'forms_complete', 'members_complete', 'traits_complete', 'resources_complete'):
        bundle['coverage'][field] = 1
    connection.execute("UPDATE coverage SET scope='complete', covenants_complete=1, operators_complete=1, forms_complete=1, members_complete=1, traits_complete=1, resources_complete=1")
