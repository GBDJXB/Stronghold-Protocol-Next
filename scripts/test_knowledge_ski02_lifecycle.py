"""SKI review 02 lifecycle regressions through the public offline CLI."""
import json
import unittest

import test_knowledge_sqlite_operators as fixtures


class SKI02Lifecycle(unittest.TestCase):
    setUp = fixtures.OperatorKnowledgeCLI.setUp
    cli = fixtures.OperatorKnowledgeCLI.cli
    build = fixtures.OperatorKnowledgeCLI.build
    query = fixtures.OperatorKnowledgeCLI.query
    save_bundle = fixtures.OperatorKnowledgeCLI.save_bundle
    write_source = fixtures.OperatorKnowledgeCLI.write_source
    add_source = fixtures.OperatorKnowledgeCLI.add_source
    refresh_hashes = fixtures.OperatorKnowledgeCLI.refresh_hashes

    def compare(self, older='old', newer='new'):
        return self.cli('compare', '--store', self.store, '--from-snapshot-id', older,
                        '--to-snapshot-id', newer)

    def edit_manifest(self, identity, change):
        path = self.store/identity/'manifest.json'
        manifest = json.loads(path.read_text('utf-8'))
        change(manifest)
        path.write_text(json.dumps(manifest), encoding='utf-8')

    def test_retained_summaries_cannot_jointly_omit_required_relation(self):
        for name in ('old', 'new'):
            self.build(name)
            def remove(manifest):
                summary = manifest['record_digests']
                for section in ('tables', 'primary_keys', 'relations'):
                    summary[section].pop('effect_parameters')
                summary['identities']['relations'].pop('effect_parameters')
            self.edit_manifest(name, remove)
            (self.store/name/'knowledge.sqlite3').unlink()
        result = self.compare()
        self.assertEqual(result['comparison_status'], 'unknown')
        self.assertEqual(result['entities'], {})
        self.assertTrue(result['unknown_reasons'])

    def test_old_v2_remains_readable_but_different_digest_semantics_are_unknown(self):
        self.build('old')
        self.build('new')
        self.edit_manifest('old', lambda manifest: manifest['record_digests'].update(
            schema='public-relational-records-v2'))
        self.assertEqual(self.query('SELECT 1', 'old')['rows'], [[1]])
        result = self.compare()
        self.assertEqual(result['comparison_status'], 'unknown')
        self.assertEqual(result['entities'], {})
        self.assertIn('incomparable digest semantics', result['unknown_reasons'])

    def test_two_complete_legacy_v2_summaries_can_still_compare(self):
        for identity in ('old', 'new'):
            self.build(identity)
            self.edit_manifest(identity, lambda manifest: manifest['record_digests'].update(
                schema='public-relational-records-v2'))
        result = self.compare()
        self.assertEqual(result['comparison_status'], 'comparable')
        self.assertEqual(result['entities']['form'], {'ordinary': 'same', 'elite': 'same'})

    def test_deep_invalid_manifest_does_not_block_default_selection_or_publish(self):
        self.build('old')
        bad = self.store/'deep'
        bad.mkdir()
        (bad/'manifest.json').write_text('{"a":' + '['*10000 + '0' + ']'*10000 + '}', encoding='utf-8')
        selected = self.cli('select', '--store', self.store, '--season', 'act3autochess',
                            '--sequence', 'V3_1')
        self.assertEqual(selected['actual_snapshot_id'], 'old')
        self.build('new')

    def test_extreme_historical_order_does_not_overflow_next_publication(self):
        self.build('old')
        self.edit_manifest('old', lambda manifest: manifest.update(publication_order=2**63-1))
        self.build('new')
        manifest = json.loads((self.store/'new'/'manifest.json').read_text('utf-8'))
        self.assertEqual(manifest['publication_order'], 2)
        selected = self.cli('select', '--store', self.store, '--season', 'act3autochess',
                            '--sequence', 'V3_1')
        self.assertEqual(selected['actual_snapshot_id'], 'new')

    def test_manifest_limitations_must_match_sql_rows(self):
        self.build('old')
        self.edit_manifest('old', lambda manifest: manifest['sources'][0].update(
            limitations=['Different provenance restriction']))
        rejected = self.query('SELECT 1', 'old', success=False)
        self.assertEqual(rejected['code'], 'snapshot_invalid')

    def test_timestamp_does_not_allow_invalid_optional_date_or_note(self):
        for index, (field, value) in enumerate([('acquired_date', 123), ('acquired_date', 'not-a-date'),
                                              ('acquisition_note', 123)]):
            with self.subTest(field=field, value=value):
                source = self.bundle['sources'][0]
                source.pop('acquired_date', None)
                source.pop('acquisition_note', None)
                source[field] = value
                self.save_bundle()
                identity = 'invalid-' + str(index)
                rejected = self.build(identity, success=False)
                self.assertEqual(rejected['code'], 'build_rejected')
                self.assertFalse((self.store/identity).exists())

    def test_elite_description_does_not_change_ordinary_form_digest(self):
        self.build('old')
        data = json.loads((self.root/'activity.json').read_text('utf-8'))
        data['activity']['AUTOCHESS']['act3autochess']['V3_1']['charChessDataDict']['elite']['desc'] = 'Changed elite description'
        self.write_source('activity', data)
        self.refresh_hashes()
        self.build('new')
        compared = self.compare()
        self.assertEqual(compared['comparison_status'], 'comparable')
        self.assertEqual(compared['entities']['form'], {'ordinary': 'same', 'elite': 'changed'})
        self.assertEqual(compared['entities']['operator']['char_example'], 'changed')


if __name__ == '__main__':
    unittest.main()
