"""SKI review 02: source semantic and coverage invariants through public CLI."""
import copy
import json
import unittest

import test_knowledge_sqlite_complete as complete


class SKIContentCLI(unittest.TestCase):
    def setUp(self):
        self.fixture = complete.CompleteKnowledgeCLI()
        self.fixture.setUp()
        self.addCleanup(self.fixture.doCleanups)

    def reject_effect(self, summary, visible, name):
        self.fixture.set_effect(summary, visible.replace('<', '&lt;').replace('>', '&gt;'))
        result = self.fixture.build(name, success=False)
        self.assertEqual(result['code'], 'build_rejected')
        self.assertFalse((self.fixture.store/name).exists())

    def season(self):
        data = json.loads((self.fixture.root/'activity.json').read_text('utf-8'))
        return data, data['activity']['AUTOCHESS']['act3autochess']['V3_1']

    def reject_data(self, data, name, expected_message=None):
        self.fixture.write_source('activity', data)
        self.fixture.refresh_hashes()
        result = self.fixture.build(name, success=False)
        self.assertEqual(result['code'], 'build_rejected')
        self.assertFalse((self.fixture.store/name).exists())
        if expected_message:
            self.assertIn(expected_message, result['message'])

    def test_trigger_subject_is_not_replaced_by_effect_target(self):
        self.reject_effect('地面干员被击倒时使场上所有干员技力+5',
                           '所有干员被击倒时使场上所有干员技力+5', 'trigger-subject')

    def test_compound_trigger_and_target_objects_keep_all_qualifiers(self):
        original = (self.fixture.root/'wiki.html').read_bytes()
        cases = [
            ('地面 干员被击倒时使场上所有干员技力+5',
             '所有 干员被击倒时使场上所有干员技力+5'),
            ('【甲】地面干员被击倒时使场上所有干员技力+5',
             '【乙】地面干员被击倒时使场上所有干员技力+5'),
            ('【甲】精锐地面干员被击倒时使场上所有干员技力+5',
             '【甲】普通地面干员被击倒时使场上所有干员技力+5'),
            ('地面干员被击倒时使【甲】地面干员技力+5',
             '地面干员被击倒时使【乙】地面干员技力+5'),
            ('地面干员被击倒时使【甲】所有干员技力+5',
             '地面干员被击倒时使【乙】所有干员技力+5'),
            ('地面干员被击倒时使【甲】精锐地面干员技力+5',
             '地面干员被击倒时使【甲】普通地面干员技力+5'),
            ('地面干员被击倒时使地面 干员技力+5',
             '地面干员被击倒时使所有 干员技力+5')]
        for index, (summary, effect) in enumerate(cases):
            with self.subTest(index=index):
                (self.fixture.root/'wiki.html').write_bytes(original)
                self.reject_effect(summary, effect, 'compound-object-'+str(index))

    def test_semicolon_does_not_inherit_previous_condition(self):
        self.reject_effect('<达到80层>所有干员攻击力+10%；所有干员技力+5',
                           '<达到80层>所有干员攻击力+10%；<达到80层>所有干员技力+5',
                           'condition-boundary')

    def test_object_whitespace_is_internal_only_and_preserves_public_source_text(self):
        summary = '【甲】精锐地面干员被击倒时使所有【乙】普通地面干员技力+5'
        effect = '【甲】精锐 地面 干员被击倒时使所有【乙】普通 地面 干员技力+5'
        self.fixture.set_effect(summary, effect)
        self.fixture.build()
        self.assertEqual(self.fixture.query('SELECT effect_source_text,source_description FROM covenants')['rows'],
                         [[effect, summary]])

    def test_probability_cannot_be_substituted_by_damage_ratio(self):
        original = (self.fixture.root/'wiki.html').read_bytes()
        for index, (probability, damage) in enumerate([
                ('20%概率', '20%法术伤害'),
                ('20% 概率', '20% 法术伤害'),
                ('20% 的 概率', '20% 的 法术伤害'),
                ('20%\t的\t概率', '20%\t的\t物理伤害')]):
            with self.subTest(probability=probability, damage=damage):
                (self.fixture.root/'wiki.html').write_bytes(original)
                self.reject_effect('造成伤害时有 ' + probability + '触发效果',
                                   '造成伤害时额外造成 ' + damage, 'percent-role-'+str(index))

    def test_unowned_elite_form_cannot_be_silently_dropped_from_complete_members(self):
        data, season = self.season()
        form = copy.deepcopy(season['charChessDataDict']['elite'])
        form['chessId'] = 'orphan-elite'
        season['charChessDataDict']['orphan-elite'] = form
        season['bondInfoDict']['exampleShip']['chessIdList'].append('orphan-elite')
        self.reject_data(data, 'unowned-member',
                         'coverage gap: source membership includes an uncollected form or edge')

    def test_unowned_form_reverse_only_membership_is_rejected(self):
        data, season = self.season()
        form = copy.deepcopy(season['charChessDataDict']['elite'])
        form['chessId'] = 'orphan-elite'
        season['charChessDataDict']['orphan-elite'] = form
        self.reject_data(data, 'reverse-only-orphan', 'reverse membership conflict')

    def test_elite_rule_cannot_coexist_with_enumerated_ordinary_members(self):
        data, season = self.season()
        season['bondInfoDict']['exampleShip'].update(
            activeCondition='BOARD_ALL_CHESS', activeConditionTemplate='count_threshold_upward_golden')
        self.reject_data(data, 'mixed-applicability',
                         'rule-only applicability conflicts with enumerated members')

    def test_complete_covenant_inventory_includes_wiki_only_rule_cards(self):
        path = self.fixture.root/'wiki.html'
        path.write_text(path.read_text('utf-8') + '''<table><tbody>
            <tr><td><b>Unexpected</b><div>激活所需人数 2</div></td></tr>
            <tr><td>所有干员的精锐状态均可激活盟约</td></tr></tbody></table>''', encoding='utf-8')
        self.fixture.refresh_hashes()
        result = self.fixture.build('wiki-only', success=False)
        self.assertEqual(result['code'], 'build_rejected')
        self.assertFalse((self.fixture.store/'wiki-only').exists())

    def test_literal_attack_speed_and_physical_damage_are_queryable_with_context(self):
        effect = '<达到50层>所有干员攻击速度+50\n造成5000点物理伤害'
        self.fixture.set_effect(effect, effect.replace('<', '&lt;').replace('>', '&gt;').replace('\n', '<br>'))
        self.fixture.build()
        rows = self.fixture.query("SELECT attribute,numeric_value,unit,condition_source_text "
                                  "FROM effect_parameters WHERE attribute IN "
                                  "('attack_speed_change','physical_damage') ORDER BY clause_index")['rows']
        self.assertEqual(rows, [['attack_speed_change', 50.0, 'attack_speed', effect],
                                ['physical_damage', 5000.0, 'damage', effect]])


if __name__ == '__main__':
    unittest.main()
