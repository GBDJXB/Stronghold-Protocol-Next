"""Audit a local full snapshot against independent fixed-source inventories.

No importer calls, network access, or media downloads. Usage:
python scripts/validate_knowledge_sqlite_complete.py --source-root PATH --database DB --compare DB2 --output report.json
"""
import argparse
import copy
from contextlib import closing
import hashlib
import json
from pathlib import Path
import re
import sqlite3
from bs4 import BeautifulSoup


def source_roster_rows(soup):
    """Identify the source roster by its table classes and direct header cells."""
    for table in soup.select('table.wikitable.mw-collapsible.mw-collapsed'):
        section = table.find_previous('h2')
        if section is None or section.get_text(strip=True) != '干员数据库':
            continue
        body = table.find('tbody', recursive=False)
        if body is None:
            continue
        rows = body.find_all('tr', recursive=False)
        if any([c.get_text(strip=True) for c in row.find_all(['td','th'], recursive=False)]
               == ['预设/原型干员','盟约','特质'] for row in rows):
            for index, row in enumerate(rows, 1):
                yield table, index, row


def roster_index(soup):
    """Resolve direct row identities once; retain DOM locations for both audits."""
    positions = {id(table): index for index, table in enumerate(soup.find_all('table'), 1)}
    result = {}
    for table, index, row in source_roster_rows(soup):
        cells = row.find_all('td', recursive=False)
        if len(cells) != 3:
            continue
        links = [a for a in cells[0].find_all('a', title=True) if a.find_parent('tr') is row]
        if not links:
            continue
        name = links[0]['title']
        assert name not in result, f'{name}: duplicate source roster row'
        result[name] = (f'table[{positions[id(table)]}]/tr[{index}]', cells)
    return result


def audit_source_links(db, season, soup, operators, forms, traits, roster=None):
    """Derive complete provenance rows from source identities and DOM positions.

    No importer helpers or database entity rows define the expected edge sets.
    Only source IDs are resolved from the already hash-checked source inventory.
    """
    roster = roster_index(soup) if roster is None else roster
    source_rows = list(db.execute('SELECT kind,source_id FROM sources'))
    source_ids = dict(source_rows)
    assert len(source_rows) == len(source_ids), 'duplicate source kinds'
    wiki, activity = source_ids['wiki_html'], source_ids['activity_json']
    prefix = 'activity.AUTOCHESS.act3autochess.V3_1'
    tables = soup.find_all('table')
    positions = {id(table): index for index, table in enumerate(tables, 1)}
    expected = {name: set() for name in ('covenant_sources', 'operator_sources',
                                        'form_sources', 'trait_sources')}
    for covenant_id, bond in season['bondInfoDict'].items():
        headings = [node for node in soup.find_all('b') if node.get_text(strip=True) == bond['name']]
        assert len(headings) == 1, f'{covenant_id}: source heading is not unique'
        table = headings[0].find_parent('table')
        expected['covenant_sources'].update({
            (covenant_id, wiki, f'table[{positions[id(table)]}]/tr[2]/td[1]', 'complete_effect_text'),
            (covenant_id, activity, prefix+'.bondInfoDict.'+covenant_id, 'identity_and_activation')})
    for operator_id, name in operators.items():
        ordinary = [form_id for form_id, record in forms.items()
                    if record[0] == operator_id and record[1] == 'ordinary']
        assert len(ordinary) == 1, f'{operator_id}: expected one ordinary source form'
        shop = season['charShopChessDatas'][ordinary[0]]
        template = shop.get('tmplId')
        name_source = source_ids['char_patch_json'] if template else source_ids['character_json']
        identity_locator = 'patchChars.'+operator_id if template else operator_id
        assert name in roster, f'{operator_id}: expected one source roster row'
        locator, _ = roster[name]
        expected['operator_sources'].update({
            (operator_id, name_source, identity_locator, 'identity_and_name'),
            (operator_id, wiki, locator, 'roster_and_trait_text')})
    expected['form_sources'] = {
        (form_id, activity, prefix+'.charChessDataDict.'+form_id, 'form_and_relations')
        for form_id in forms}
    expected['trait_sources'] = {
        (trait_id, activity, prefix+'.garrisonDataDict.'+trait_id, 'trait_and_parameters')
        for trait_id in traits}
    for table, rows in expected.items():
        actual = list(db.execute('SELECT * FROM '+table))
        assert len(actual) == len(rows) and set(actual) == rows, f'{table}: source linkage differs'


def audit(root, database, compare=None):
    if not __debug__:
        raise RuntimeError('complete-source audit requires Python assertions; optimized execution is unsupported')

    def load(path):
        return json.loads((root/path).read_text(encoding='utf-8'))
    data = load('upstream/activity_table.json')
    season = data['activity']['AUTOCHESS']['act3autochess']['V3_1']
    chars, patches = load('upstream/character_table.json'), load('upstream/char_patch_table.json')['patchChars']
    inventory = load('coverage-inventory.json')
    raw = (root/'exploration/round2/record.html').read_bytes()
    assert hashlib.sha256(raw).hexdigest() == inventory['source_sha256']
    for source in load('upstream/fetch-metadata.json'):
        if source['file'] in ('activity_table.json','character_table.json','char_patch_table.json'):
            assert hashlib.sha256((root/'upstream'/source['file']).read_bytes()).hexdigest() == source['sha256']
    # Independent pre-existing census contains names/members/resources from Wiki.
    wiki_ops = {record['name']: record for record in inventory['operators']}
    wiki_covenants = {record['name']: record for record in inventory['covenants']}
    expected_ops, expected_forms, expected_members, expected_traits, expected_links = {}, {}, set(), {}, set()
    for key, form in season['charChessDataDict'].items():
        if 'diy' in key or not form['upgradeChessId']:
            continue
        shop = season['charShopChessDatas'][key]
        oid = shop['tmplId'] or shop['charId']
        if shop['isHidden'] and oid not in {'char_616_pithst','char_618_acrbot'}:
            continue
        assert oid not in expected_ops
        name = (patches if shop['tmplId'] else chars)[oid]['name']
        expected_ops[oid] = name
        for fid,state in [(key,'ordinary'),(form['upgradeChessId'],'elite')]:
            f = season['charChessDataDict'][fid]
            expected_forms[fid] = (oid,state,f['desc'])
            expected_members.update((fid,bid) for bid in f['bondIds'])
            for position,tid in enumerate(f['garrisonIds']):
                expected_traits[tid] = season['garrisonDataDict'][tid]
                expected_links.add((fid,tid,position))
    assert set(expected_ops.values()) == set(wiki_ops)
    assert {(expected_ops[expected_forms[fid][0]],season['bondInfoDict'][bid]['name']) for fid,bid in expected_members if expected_forms[fid][1]=='ordinary'} == {(name,b) for name,r in wiki_ops.items() for b in r['memberships']}
    soup = BeautifulSoup(raw,'html.parser')
    with closing(sqlite3.connect(Path(database).resolve().as_uri()+"?mode=ro",uri=True)) as db:
        expected_hashes = {'wiki_html':hashlib.sha256(raw).hexdigest(),
            'activity_json':hashlib.sha256((root/'upstream/activity_table.json').read_bytes()).hexdigest(),
            'character_json':hashlib.sha256((root/'upstream/character_table.json').read_bytes()).hexdigest(),
            'char_patch_json':hashlib.sha256((root/'upstream/char_patch_table.json').read_bytes()).hexdigest()}
        assert dict(db.execute('SELECT kind,sha256 FROM sources')) == expected_hashes
        roster = roster_index(soup)
        audit_source_links(db, season, soup, expected_ops, expected_forms, expected_traits, roster)
        assert db.execute("SELECT url FROM sources WHERE kind='wiki_html'").fetchone() == ('https://prts.wiki/w/卫戍协议·规程/PRTS盟约记录',)
        assert db.execute('SELECT client_build FROM snapshot_metadata').fetchone() == (None,)
        assert dict(db.execute('SELECT operator_id,name FROM operators')) == expected_ops
        assert {r[0]:r[1:] for r in db.execute('SELECT form_id,operator_id,form_state,description FROM operator_forms')} == expected_forms
        assert set(db.execute('SELECT form_id,covenant_id FROM form_memberships')) == expected_members
        assert set(db.execute('SELECT form_id,trait_id,trait_index FROM form_traits')) == expected_links
        assert {r[0] for r in db.execute('SELECT trait_id FROM traits')} == set(expected_traits)
        for tid,t in expected_traits.items():
            assert db.execute('SELECT description,garrison_description,event_type,effect_type FROM traits WHERE trait_id=?',(tid,)).fetchone() == (t['description'],t['garrisonDesc'],t['eventType'],t['effectType'])
            got = list(db.execute('SELECT parameter_key,source_value,source_value_text,semantic_status,unit FROM trait_parameters WHERE trait_id=? ORDER BY parameter_index',(tid,)))
            assert got == [(p['key'],p['value'],p['valueStr'],'unknown',None) for p in t['blackboard']]
        for bid,bond in season['bondInfoDict'].items():
            name = bond['name']
            stored = db.execute('SELECT name,activation_count,effect_source_text,source_description FROM covenants WHERE covenant_id=?',(bid,)).fetchone()
            assert stored[:2] == (name,bond['activeCount']) and stored[3] == bond['desc']
            table = next(b for b in soup.find_all('b') if b.get_text(strip=True)==name).find_parent('table')
            rows = table.find('tbody',recursive=False).find_all('tr',recursive=False)
            # Audit rendered rule text independently; hidden Wiki tooltips are
            # explanatory page content, not part of the visible covenant rule.
            visible = copy.deepcopy(rows[1])
            for node in list(visible.find_all(True)):
                if node.parent is None:
                    continue
                style = node.get('style', '')
                if (node.has_attr('hidden') or
                        re.search(r'(?:^|;)\s*(?:display\s*:\s*none|visibility\s*:\s*hidden)\s*(?:!important\s*)?(?:;|$)', style, re.I)):
                    node.decompose()
            assert re.sub(r'\s+','',stored[2]) == re.sub(r'\s+','',visible.get_text()), f'{name}: visible Wiki rule differs'
            assert db.execute('SELECT url,srcset,resource_source_id FROM resources WHERE covenant_id=?',(bid,)).fetchone() == (wiki_covenants[name]['icon']['src'],wiki_covenants[name]['icon']['srcset'],bond['iconId'])
        for oid,name in expected_ops.items():
            assert name in roster, f'{name}: missing source roster row'
            cell = copy.deepcopy(roster[name][1][2])
            label = next(div for div in cell.find_all('div',recursive=False) if re.search(r'position\s*:\s*absolute',div.get('style','')))
            type_text = label.get_text(strip=True)
            label.decompose()
            records = list(db.execute('SELECT type_source_text,source_text FROM operator_wiki_traits WHERE operator_id=? ORDER BY segment_index',(oid,)))
            assert all(record[0]==type_text for record in records)
            assert re.sub(r'\s+','',''.join(record[1] for record in records)) == re.sub(r'\s+','',cell.get_text())
            assert db.execute('SELECT url,srcset FROM resources WHERE operator_id=?',(oid,)).fetchone() == (wiki_ops[name]['portrait']['src'],wiki_ops[name]['portrait']['srcset'])
        assert db.execute("SELECT membership_mode,eligible_form_state FROM covenant_applicability WHERE covenant_id='suntShip'").fetchone() == ('rule','elite')
        assert db.execute("SELECT COUNT(*) FROM form_memberships WHERE covenant_id='suntShip'").fetchone() == (0,)
        special = db.execute("SELECT effect_source_text FROM covenants WHERE covenant_id='suntShip'").fetchone()[0]
        assert '<在场2名精锐状态的干员>精锐状态的干员攻击力+30%' in special
        assert '<在场5名精锐状态的干员>精锐状态的干员技力消耗-30%' in special
        assert '(23+0.9×层数)%' in db.execute("SELECT effect_source_text FROM covenants WHERE covenant_id='yanShip'").fetchone()[0]
        assert list(db.execute("SELECT numeric_value,unit FROM effect_parameters WHERE covenant_id='suntShip' AND attribute='eligible_elite_count' ORDER BY clause_index")) == [(2.0,'operator'),(5.0,'operator')]
        assert list(db.execute("SELECT numeric_value,unit FROM effect_parameters WHERE covenant_id='suntShip' AND unit='percent' ORDER BY clause_index")) == [(30.0,'percent'),(-30.0,'percent')]
        assert db.execute("SELECT expression,unit FROM effect_parameters WHERE covenant_id='yanShip' AND expression='+(23+0.9×层数)'").fetchone() == ('+(23+0.9×层数)','percent')
        swift_id, swift_effect = db.execute("SELECT covenant_id,effect_source_text FROM covenants WHERE name='迅捷'").fetchone()
        assert '回复12点技力' in swift_effect and '<达到40层>' in swift_effect and '回复15点技力' in swift_effect
        assert list(db.execute("SELECT numeric_value,expression,unit,condition_source_text FROM effect_parameters WHERE covenant_id=? AND attribute='sp_recovery' ORDER BY clause_index", (swift_id,))) == [
            (12.0, '12', 'skill_point', swift_effect), (15.0, '15', 'skill_point', swift_effect)]
        assert db.execute("SELECT numeric_value,unit FROM effect_parameters WHERE covenant_id=? AND attribute='covenant_layer_threshold'", (swift_id,)).fetchone() == (40.0, 'covenant_layer')
        unyielding_id, unyielding_effect = db.execute("SELECT covenant_id,effect_source_text FROM covenants WHERE name='不屈'").fetchone()
        assert '<在场3名不同【不屈】干员>' in unyielding_effect and '场上所有干员技力+5' in unyielding_effect
        assert db.execute("SELECT numeric_value,unit,condition_source_text FROM effect_parameters WHERE covenant_id=? AND attribute='sp_change'", (unyielding_id,)).fetchone() == (5.0, 'skill_point', unyielding_effect)
        vision_id, vision_effect = db.execute("SELECT covenant_id,effect_source_text FROM covenants WHERE name='远见'").fetchone()
        assert '<每叠加10层>获得一次2资金' in vision_effect
        assert '<首次到达80层>' in vision_effect and '<首次到达150层>' in vision_effect
        assert db.execute("SELECT numeric_value,unit,condition_source_text FROM effect_parameters WHERE covenant_id=? AND attribute='funds_gain'", (vision_id,)).fetchone() == (2.0, 'fund', vision_effect)
        assert list(db.execute("SELECT numeric_value,unit,condition_source_text FROM effect_parameters WHERE covenant_id=? AND attribute='purchase_price_change' ORDER BY clause_index", (vision_id,))) == [(-1.0, 'fund', vision_effect)] * 2
        assert list(db.execute("SELECT numeric_value,unit FROM effect_parameters WHERE covenant_id=? AND attribute='covenant_layer_interval'", (vision_id,))) == [(10.0, 'covenant_layer')]
        assert list(db.execute("SELECT numeric_value,unit FROM effect_parameters WHERE covenant_id=? AND attribute='covenant_layer_threshold' ORDER BY clause_index", (vision_id,))) == [(80.0, 'covenant_layer'), (150.0, 'covenant_layer')]
        raid_id, raid_effect = db.execute("SELECT covenant_id,effect_source_text FROM covenants WHERE name='突袭'").fetchone()
        assert '<达到50层>所有干员攻击速度+50' in raid_effect
        assert db.execute("SELECT numeric_value,unit,condition_source_text FROM effect_parameters WHERE covenant_id=? AND attribute='attack_speed_change'", (raid_id,)).fetchone() == (50.0, 'attack_speed', raid_effect)
        egir_id, egir_effect = db.execute("SELECT covenant_id,effect_source_text FROM covenants WHERE name='阿戈尔'").fetchone()
        assert '造成5000点物理伤害' in egir_effect
        assert db.execute("SELECT numeric_value,unit,condition_source_text FROM effect_parameters WHERE covenant_id=? AND attribute='physical_damage'", (egir_id,)).fetchone() == (5000.0, 'damage', egir_effect)
        assert db.execute("SELECT numeric_value,unit FROM trait_confirmed_parameters WHERE trait_id='garrison_08_a' AND parameter_key='bond_add_count'").fetchone() == (1.0,'covenant_layer')
        assert db.execute("SELECT numeric_value,unit FROM trait_confirmed_parameters WHERE trait_id='garrison_08_b' AND parameter_key='max_add_count_per_battle'").fetchone() == (16.0,'covenant_layer_per_round')
        assert db.execute("SELECT description,garrison_description FROM traits WHERE trait_id='garrison_169_a'").fetchone() == (None,None)
        assert not db.execute('PRAGMA foreign_key_check').fetchall()
        assert db.execute('PRAGMA integrity_check').fetchone() == ('ok',)
        assert db.execute('SELECT scope,covenants_complete,operators_complete,forms_complete,members_complete,traits_complete,resources_complete FROM coverage').fetchone() == ('complete',1,1,1,1,1,1)
        normalized = business(db)
    if compare:
        with closing(sqlite3.connect(Path(compare).resolve().as_uri()+"?mode=ro",uri=True)) as second:
            assert normalized == business(second), 'normalized business content differs between builds'
    return dict(status='passed',scope='fixed PRTS material only; not current-client/game/SR acceptance',
                covenants=len(wiki_covenants),operators=len(expected_ops),forms=len(expected_forms),
                memberships=len(expected_members),traits=len(expected_traits),
                covenant_icons=len(wiki_covenants),operator_portraits=len(expected_ops),
                form_trait_id_differences=sum(season['charChessDataDict'][fid]['garrisonIds'] != season['charChessDataDict'][season['charChessDataDict'][fid]['upgradeChessId']]['garrisonIds'] for fid,f in season['charChessDataDict'].items() if fid in expected_forms and expected_forms[fid][1]=='ordinary'),
                business_sha256=hashlib.sha256(json.dumps(normalized,ensure_ascii=False,sort_keys=True).encode()).hexdigest(),
                comparison_equal=bool(compare), source_html_sha256=hashlib.sha256(raw).hexdigest(),
                verified='all identities, every form membership/trait edge, all entity-source links with roles and locators, all source raw trait parameters, all covenant JSON and Wiki effect texts, all143 operator Wiki trait texts, every resource URL/srcset, NULL source text, literal special/conditional rules, integrity')


def business(db):
    result = {}
    for (name,) in db.execute("SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%' ORDER BY name"):
        if name in ('snapshot_metadata', 'publication_receipt'):
            continue
        result[name] = sorted(db.execute('SELECT * FROM "'+name.replace('"','""')+'"').fetchall(),key=lambda row:json.dumps(row,ensure_ascii=False))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source-root',type=Path,required=True)
    parser.add_argument('--database',type=Path,required=True)
    parser.add_argument('--compare',type=Path)
    parser.add_argument('--output',type=Path)
    args = parser.parse_args()
    report = audit(args.source_root,args.database,args.compare)
    encoded = json.dumps(report,ensure_ascii=False,indent=2)+'\n'
    if args.output:
        args.output.write_text(encoded,encoding='utf-8')
    print(encoded)

if __name__ == '__main__':
    main()
