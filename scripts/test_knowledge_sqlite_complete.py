"""Complete declared coverage through CLI and documented public SQL."""
import json
import unittest
import test_knowledge_sqlite_operators as operators

class CompleteKnowledgeCLI(unittest.TestCase):
    cli = operators.OperatorKnowledgeCLI.cli
    build = operators.OperatorKnowledgeCLI.build
    query = operators.OperatorKnowledgeCLI.query
    save_bundle = operators.OperatorKnowledgeCLI.save_bundle
    add_source = operators.OperatorKnowledgeCLI.add_source
    write_source = operators.OperatorKnowledgeCLI.write_source
    refresh_hashes = operators.OperatorKnowledgeCLI.refresh_hashes

    def setUp(self):
        operators.OperatorKnowledgeCLI.setUp(self)
        self.bundle['coverage']['scope'] = 'complete'
        path = self.root / 'wiki.html'
        html = path.read_text('utf-8').replace('<b>Example</b>', '<img src="https://example.invalid/icon.png"><b>Example</b>')
        html = html.replace('<a title="Operator">Operator</a></td><td>Example', '<a title="Operator"><img id="charicon" src="https://example.invalid/portrait.png">Operator</a></td><td>Example')
        path.write_text(html, encoding='utf-8')
        data = json.loads((self.root / 'activity.json').read_text('utf-8'))
        season = data['activity']['AUTOCHESS']['act3autochess']['V3_1']
        season['bondInfoDict']['exampleShip']['iconId'] = 'icon_exampleShip'
        season['charShopChessDatas']['ordinary'].update(isHidden=False)
        self.write_source('activity', data)
        self.refresh_hashes()

    def test_complete_coverage_preserves_resource_identity_and_wiki_effect(self):
        self.build()
        self.assertEqual(self.query("SELECT scope,resources_complete,forms_complete FROM coverage")['rows'], [['complete',1,1]])
        self.assertEqual(self.query("SELECT resource_kind,resource_namespace,resource_source_id FROM resources ORDER BY resource_kind")['rows'], [
            ['covenant_icon','prts.activity_table.bondInfoDict.iconId','icon_exampleShip'],
            ['operator_portrait','prts.character_table','char_example']])
        self.assertEqual(self.query("SELECT source_text FROM covenant_effect_clauses ORDER BY clause_index")['rows'], [['First +10%'],['Only when active.']])

    def test_conflicting_covenant_card_members_cannot_publish_complete(self):
        path = self.root / 'wiki.html'
        original = path.read_text('utf-8')
        for failure, replacement in [('missing', ''),
                                     ('renamed', '<a title="Other">Other</a>'),
                                     ('unexpected', '<a title="Operator">Operator</a><a title="Other">Other</a>'),
                                     ('duplicate', '<a title="Operator">Operator</a>' * 2)]:
            with self.subTest(failure=failure):
                path.write_text(original.replace('<a title="Operator">Operator</a>', replacement, 1),
                                encoding='utf-8')
                self.refresh_hashes()
                result = self.build('card-' + failure, success=False)
                self.assertEqual(result['code'], 'build_rejected')
                self.assertIn('member', result['message'])
                self.assertFalse((self.store / ('card-' + failure)).exists())

    def test_explicit_skill_point_recovery_keeps_probability_and_layer_conditions(self):
        path = self.root / 'wiki.html'
        first = '【迅捷】干员技能结束时有(20+0.35×层数)%概率立刻回复12点技力'
        second = '<达到40层>所有干员技能结束时有等概率额外回复15点技力'
        effect = first + '\n' + second
        path.write_text(path.read_text('utf-8').replace('First +10%<br>Only when active.',
                        first + '<br>' + second.replace('<', '&lt;').replace('>', '&gt;')),
                        encoding='utf-8')
        self.refresh_hashes()
        self.build()
        result = self.query("""SELECT numeric_value,expression,unit,condition_source_text
            FROM effect_parameters WHERE attribute='sp_recovery' ORDER BY clause_index""")
        self.assertEqual(result['rows'], [[12.0, '12', 'skill_point', effect],
                                          [15.0, '15', 'skill_point', effect]])
        self.assertEqual(self.query("""SELECT numeric_value,unit FROM effect_parameters
            WHERE attribute='covenant_layer_threshold'""")['rows'], [[40.0, 'covenant_layer']])
        self.assertEqual(self.query("""SELECT expression,numeric_value FROM effect_parameters
            WHERE unit='percent'""")['rows'], [['(20+0.35×层数)', None]])

    def test_rule_only_covenant_keeps_elite_applicability_without_members(self):
        path = self.root / 'wiki.html'
        path.write_text(path.read_text('utf-8') + '''<table><tbody>
            <tr><td><img src="https://example.invalid/special.png"><b>Special</b><div>激活所需人数 2</div></td></tr>
            <tr><td>&lt;在场2名精锐状态的干员&gt;精锐状态的干员攻击力+30%<br>
            &lt;在场5名精锐状态的干员&gt;精锐状态的干员技力消耗-30%<br>所有干员的精锐状态均可激活盟约</td></tr>
            </tbody></table>''', encoding='utf-8')
        data = json.loads((self.root / 'activity.json').read_text('utf-8'))
        season = data['activity']['AUTOCHESS']['act3autochess']['V3_1']
        season['bondInfoDict']['specialShip'] = dict(bondId='specialShip',name='Special',activeCount=2,
            activeCondition='BOARD_ALL_CHESS',activeConditionTemplate='count_threshold_upward_golden',
            activeParamList=['2'],desc='所有干员的精锐状态均可激活盟约',chessIdList=[],iconId='special_icon')
        self.bundle['coverage']['covenant_ids'].append('specialShip')
        self.write_source('activity',data)
        self.refresh_hashes()
        self.build()
        self.assertEqual(self.query("SELECT membership_mode,eligible_form_state FROM covenant_applicability WHERE covenant_id='specialShip'")['rows'], [['rule','elite']])
        self.assertEqual(self.query("SELECT COUNT(*) FROM form_memberships WHERE covenant_id='specialShip'")['rows'], [[0]])
        self.assertEqual(self.query("SELECT numeric_value,unit FROM effect_parameters WHERE covenant_id='specialShip' AND unit='percent' ORDER BY clause_index")['rows'], [[30.0,'percent'],[-30.0,'percent']])
        self.assertEqual(self.query("SELECT numeric_value,unit FROM effect_parameters WHERE covenant_id='specialShip' AND attribute='eligible_elite_count' ORDER BY clause_index")['rows'], [[2.0,'operator'],[5.0,'operator']])

    def test_confirmed_layers_keep_condition_and_cap_unit_without_guessing_other_keys(self):
        data = json.loads((self.root / 'activity.json').read_text('utf-8'))
        trait = data['activity']['AUTOCHESS']['act3autochess']['V3_1']['garrisonDataDict']['trait_a']
        trait['description'] = '<战斗中>每击倒一名敌人使已激活盟约层数+1（每回合至多叠加8层）'
        trait['blackboard'].append(dict(key='max_add_count_per_battle',value=8,valueStr=None))
        self.write_source('activity',data)
        self.refresh_hashes()
        self.build()
        self.assertEqual(self.query("SELECT parameter_key,numeric_value,unit,condition_source_text FROM trait_confirmed_parameters WHERE trait_id='trait_a' ORDER BY parameter_key")['rows'], [
            ['bond_add_count',1.0,'covenant_layer',trait['description']],
            ['max_add_count_per_battle',8.0,'covenant_layer_per_round',trait['description']]])
        self.assertEqual(self.query("SELECT semantic_status,unit FROM trait_parameters WHERE trait_id='trait_a' AND parameter_key='bond_type'")['rows'], [['unknown',None]])

    def test_incomplete_declarations_and_missing_resource_do_not_publish_as_complete(self):
        self.build()
        before = (self.store/'sqlite-one'/'knowledge.sqlite3').read_bytes()
        self.bundle['coverage']['operator_ids'] = []
        self.save_bundle()
        self.assertIn('coverage gap', self.build('missing-roster',success=False)['message'])
        self.bundle['coverage']['operator_ids'] = ['char_example']
        path = self.root/'wiki.html'
        path.write_text(path.read_text('utf-8').replace('id="charicon"','id="unavailable"'),encoding='utf-8')
        self.refresh_hashes()
        self.assertIn('missing Wiki portrait URL',self.build('missing-resource',success=False)['message'])
        self.assertFalse((self.store/'missing-resource').exists())
        self.assertFalse((self.store/'missing-roster').exists())
        self.assertEqual(before,(self.store/'sqlite-one'/'knowledge.sqlite3').read_bytes())

    def test_missing_trait_structure_fails_but_source_null_text_stays_unknown(self):
        data = json.loads((self.root/'activity.json').read_text('utf-8'))
        trait = data['activity']['AUTOCHESS']['act3autochess']['V3_1']['garrisonDataDict']['trait_a']
        trait['description'] = None
        trait['garrisonDesc'] = None
        self.write_source('activity',data)
        self.refresh_hashes()
        self.build()
        self.assertEqual(self.query("SELECT description,garrison_description FROM traits WHERE trait_id='trait_a'")['rows'],[[None,None]])
        self.assertEqual(self.query("SELECT description FROM operator_forms WHERE form_id='ordinary'")['rows'],[['Conditional +1']])
        del trait['blackboard']
        self.write_source('activity',data)
        self.refresh_hashes()
        self.assertEqual(self.build('missing-structure',success=False)['code'],'build_rejected')
        self.assertFalse((self.store/'missing-structure').exists())

    def test_explicit_percentage_conflict_between_fixed_sources_cannot_publish(self):
        data = json.loads((self.root/'activity.json').read_text('utf-8'))
        data['activity']['AUTOCHESS']['act3autochess']['V3_1']['bondInfoDict']['exampleShip']['desc'] = 'First +11%'
        self.write_source('activity',data)
        self.refresh_hashes()
        self.assertIn('conflicting explicit percentage',self.build('conflict',success=False)['message'])
        self.assertFalse((self.store/'conflict').exists())

    def set_effect(self, summary, html):
        data = json.loads((self.root/'activity.json').read_text('utf-8'))
        data['activity']['AUTOCHESS']['act3autochess']['V3_1']['bondInfoDict']['exampleShip']['desc'] = summary
        self.write_source('activity', data)
        path = self.root/'wiki.html'
        path.write_text(path.read_text('utf-8').replace('First +10%<br>Only when active.', html), encoding='utf-8')
        self.refresh_hashes()

    def test_explicit_recovery_conflict_cannot_publish(self):
        self.set_effect('干员技能结束时立刻回复12点技力', '干员技能结束时立刻回复99点技力')
        self.assertEqual(self.build('recovery-conflict', success=False)['code'], 'build_rejected')
        self.assertFalse((self.store/'recovery-conflict').exists())

    def test_percentages_cannot_be_swapped_between_ordinary_and_elite_targets(self):
        self.set_effect('普通干员攻击力+10%，精锐干员攻击力+90%',
                        '普通干员攻击力+90%，精锐干员攻击力+10%')
        self.assertEqual(self.build('target-conflict', success=False)['code'], 'build_rejected')
        self.assertFalse((self.store/'target-conflict').exists())

    def test_dangling_source_membership_cannot_publish_complete(self):
        data = json.loads((self.root/'activity.json').read_text('utf-8'))
        data['activity']['AUTOCHESS']['act3autochess']['V3_1']['bondInfoDict']['exampleShip']['chessIdList'].append('missing-form')
        self.write_source('activity', data)
        self.refresh_hashes()
        self.assertEqual(self.build('dangling', success=False)['code'], 'build_rejected')
        self.assertFalse((self.store/'dangling').exists())

    def test_empty_operator_selection_cannot_skip_source_membership_validation(self):
        from bs4 import BeautifulSoup
        self.bundle['coverage']['operator_ids'] = []
        data = json.loads((self.root/'activity.json').read_text('utf-8'))
        season = data['activity']['AUTOCHESS']['act3autochess']['V3_1']
        season['charChessDataDict'] = {}
        season['charShopChessDatas'] = {}
        season['bondInfoDict']['exampleShip']['chessIdList'] = ['missing-form']
        self.write_source('activity', data)
        path = self.root/'wiki.html'
        soup = BeautifulSoup(path.read_text('utf-8'), 'html.parser')
        for img in soup.select('img#charicon'):
            img.find_parent('tr').decompose()
        path.write_text(str(soup), encoding='utf-8')
        self.refresh_hashes()
        result = self.build('empty-roster-dangling', success=False)
        self.assertEqual(result['code'], 'build_rejected')
        self.assertIn('nonexistent form', result['message'])
        self.assertFalse((self.store/'empty-roster-dangling').exists())

    def test_explicit_parameters_keep_events_and_comma_separated_targets(self):
        cases = [
            ('普通干员技能结束时，有概率回复12点技力',
             '精锐干员技能开始时，有概率回复12点技力'),
            ('普通干员攻击时，攻击力+10%；精锐干员攻击时，攻击力+90%',
             '普通干员攻击时，攻击力+90%；精锐干员攻击时，攻击力+10%'),
            ('<首次达到80层>获得一次2资金\n<首次达到150层>获得一次3资金',
             '<首次到达80层>获得一次3资金\n<首次到达150层>获得一次2资金'),
            ('<在场2名干员>攻击力+10%；<在场3名干员>攻击力+90%',
             '<在场2名干员>攻击力+90%；<在场3名干员>攻击力+10%')]
        original = (self.root/'wiki.html').read_text('utf-8')
        for index, (summary, visible) in enumerate(cases):
            with self.subTest(index=index):
                (self.root/'wiki.html').write_text(original, encoding='utf-8')
                self.set_effect(summary, visible.replace('<', '&lt;').replace('>', '&gt;').replace('\n','<br>'))
                result = self.build('context-'+str(index), success=False)
                self.assertEqual(result['code'], 'build_rejected')
                self.assertIn('parameter context', result['message'])
                self.assertFalse((self.store/('context-'+str(index))).exists())

    def test_hidden_tooltip_is_excluded_from_effect_but_raw_evidence_is_preserved(self):
        html = '敌人<span>隐匿<span style="display: none">术语: 隐匿<br>隐藏释义</span></span>效果失效'
        self.set_effect('敌人隐匿效果失效', html)
        self.build()
        self.assertEqual(self.query('SELECT effect_source_text FROM covenants')['rows'], [['敌人隐匿效果失效']])
        self.assertEqual(self.query('SELECT source_text FROM covenant_effect_clauses')['rows'], [['敌人隐匿效果失效']])
        evidence = self.store/'sqlite-one'/'evidence'/'source-0000.html'
        self.assertIn('隐藏释义', evidence.read_text('utf-8'))

    def test_funds_skill_points_and_layer_conditions_are_queryable(self):
        effect = ('<每叠加10层>获得一次2资金\n<首次到达80层>所有干员购买价格永久-1资金\n'
                  '<首次到达150层>所有干员购买价格额外永久-1资金\n<在场3名干员>地面干员被击倒时使场上所有干员技力+5')
        self.set_effect(effect.replace('到达', '达到'), effect.replace('<', '&lt;').replace('>', '&gt;').replace('\n','<br>'))
        self.build()
        self.assertEqual(self.query("SELECT numeric_value,unit FROM effect_parameters WHERE unit='fund' ORDER BY clause_index")['rows'],
                         [[2.0,'fund'],[-1.0,'fund'],[-1.0,'fund']])
        self.assertEqual(self.query("SELECT numeric_value,unit FROM effect_parameters WHERE unit='skill_point'")['rows'], [[5.0,'skill_point']])
        self.assertEqual(self.query("SELECT numeric_value FROM effect_parameters WHERE unit='covenant_layer' ORDER BY clause_index")['rows'], [[10.0],[80.0],[150.0]])
        contexts = self.query("SELECT DISTINCT condition_source_text FROM effect_parameters WHERE unit IN ('fund','skill_point')")['rows']
        self.assertEqual(contexts, [[effect]])

if __name__ == '__main__':
    unittest.main()
