"""Public rejection matrix: mutate one invariant while keeping source hashes valid."""
import hashlib
import json
import unittest

import test_knowledge_sqlite_complete as complete
import test_knowledge_sqlite_contract as contract


class KnowledgeInvariantMatrix(unittest.TestCase):
    def test_source_membership_mutations_preserve_existing_publication(self):
        cases = ('delete_forward', 'delete_reverse', 'duplicate_forward',
                 'duplicate_reverse', 'missing_target', 'empty_forms')
        for case in cases:
            with self.subTest(case=case):
                fixture = complete.CompleteKnowledgeCLI()
                fixture.setUp()
                try:
                    fixture.build('retained')
                    retained = {p.relative_to(fixture.store).as_posix():
                                hashlib.sha256(p.read_bytes()).hexdigest()
                                for p in (fixture.store/'retained').rglob('*') if p.is_file()}
                    data = json.loads((fixture.root/'activity.json').read_text('utf-8'))
                    season = data['activity']['AUTOCHESS']['act3autochess']['V3_1']
                    forward = season['bondInfoDict']['exampleShip']['chessIdList']
                    reverse = season['charChessDataDict']['ordinary']['bondIds']
                    if case == 'delete_forward':
                        forward.remove('ordinary')
                    elif case == 'delete_reverse':
                        reverse.clear()
                    elif case == 'duplicate_forward':
                        forward.append('ordinary')
                    elif case == 'duplicate_reverse':
                        reverse.append('exampleShip')
                    elif case == 'missing_target':
                        del season['charChessDataDict']['elite']
                    else:
                        season['charChessDataDict'].clear()
                    fixture.write_source('activity', data)
                    fixture.refresh_hashes()
                    rejected = fixture.build('rejected', success=False)
                    self.assertEqual(rejected['code'], 'build_rejected')
                    self.assertFalse((fixture.store/'rejected').exists())
                    self.assertEqual(retained, {
                        p.relative_to(fixture.store).as_posix():
                        hashlib.sha256(p.read_bytes()).hexdigest()
                        for p in (fixture.store/'retained').rglob('*') if p.is_file()})
                    self.assertEqual(fixture.query('SELECT 1', 'retained')['rows'], [[1]])
                finally:
                    fixture.doCleanups()

    def test_contract_mutations_reject_even_with_updated_database_hash(self):
        cases = [
            ('deleted_relation', 'DROP TABLE covenant_sources'),
            ('renamed_column', 'ALTER TABLE source_limitations RENAME COLUMN limitation TO renamed'),
            ('wrong_relation_kind', 'DROP TABLE covenant_sources; '
             'CREATE VIEW covenant_sources AS SELECT NULL AS covenant_id, NULL AS source_id, '
             'NULL AS locator, NULL AS role'),
        ]
        for name, sql in cases:
            with self.subTest(case=name):
                fixture = contract.SQLitePublicContract()
                fixture.setUp()
                try:
                    fixture.build('old')
                    fixture.build('new')
                    fixture.mutate_publication('new', sql)
                    self.assertEqual(fixture.query('SELECT 1', 'new', success=False)['code'],
                                     'snapshot_invalid')
                    result = fixture.cli('select', '--store', fixture.store,
                                         '--season', 'act3autochess', '--sequence', 'V3_1')
                    self.assertEqual(result['actual_snapshot_id'], 'old')
                finally:
                    fixture.doCleanups()


if __name__ == '__main__':
    unittest.main()
