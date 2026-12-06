"""Consumer snapshot selection and pinned read contracts through the CLI."""
import os
from contextlib import closing
import hashlib
import io
import json
from pathlib import Path
import sqlite3
import unittest
from unittest.mock import patch

import knowledge_sqlite_selection as selection

import test_knowledge_sqlite as fixtures


class SQLiteKnowledgeSelection(unittest.TestCase):
    setUp = fixtures.SQLiteKnowledgeCLI.setUp
    save_bundle = fixtures.SQLiteKnowledgeCLI.save_bundle
    cli = fixtures.SQLiteKnowledgeCLI.cli
    build = fixtures.SQLiteKnowledgeCLI.build

    def select(self, *args, success=True):
        return self.cli('select', '--store', self.store, '--season', 'act3autochess',
                        '--sequence', 'V3_1', *args, success=success)

    def edit_manifest(self, snapshot, edit):
        path = self.store / snapshot / 'manifest.json'
        manifest = json.loads(path.read_text(encoding='utf-8'))
        edit(manifest)
        path.write_text(json.dumps(manifest), encoding='utf-8')

    def change_description(self, description):
        path = self.root / 'activity.json'
        data = json.loads(path.read_text(encoding='utf-8'))
        data['activity']['AUTOCHESS']['act3autochess']['V3_1']['bondInfoDict']['exampleShip']['desc'] = description
        path.write_text(json.dumps(data), encoding='utf-8')
        self.bundle['sources'][1]['sha256'] = hashlib.sha256(path.read_bytes()).hexdigest()
        self.save_bundle()

    def build_context(self, snapshot, season, sequence):
        path = self.root / 'activity.json'
        original = path.read_bytes()
        data = json.loads(original)
        data['activity']['AUTOCHESS'] = {season: {sequence:
            data['activity']['AUTOCHESS']['act3autochess']['V3_1']}}
        path.write_text(json.dumps(data), encoding='utf-8')
        self.bundle['sources'][1]['sha256'] = hashlib.sha256(path.read_bytes()).hexdigest()
        self.bundle['applicability'].update(season=season, sequence=sequence)
        self.save_bundle()
        self.build(snapshot)
        path.write_bytes(original)
        self.bundle['sources'][1]['sha256'] = hashlib.sha256(original).hexdigest()
        self.bundle['applicability'].update(season='act3autochess', sequence='V3_1')
        self.save_bundle()

    def test_latest_uses_publication_order_while_explicit_old_snapshot_is_honored(self):
        self.build('old')
        self.build('new')
        os.utime(self.store / 'old' / 'manifest.json', (2000000000, 2000000000))
        os.utime(self.store / 'new' / 'manifest.json', (1000000000, 1000000000))
        result = self.select()
        self.assertEqual(result['actual_snapshot_id'], 'new')
        self.assertEqual(result['selection_reason'], 'latest_compatible')
        old = self.select('--snapshot-id', 'old')
        self.assertEqual(old['actual_snapshot_id'], 'old')
        self.assertEqual(old['requested_snapshot_id'], 'old')
        self.assertEqual(old['selection_reason'], 'explicit')

    def test_saved_selection_remains_pinned_after_publish_and_fails_if_database_disappears(self):
        self.build('old')
        selected = self.select()
        selection_path = self.root / 'selection.json'
        selection_path.write_text(json.dumps(selected), encoding='utf-8')
        self.change_description('New publication rule')
        self.build('new')
        result = self.cli('sql', '--store', self.store, '--selection', selection_path,
                          '--query', 'SELECT source_description FROM covenants')
        self.assertEqual(result['rows'], [['Condensed source description']])
        self.assertEqual(result['selection_reason'], 'pinned')
        (self.store / 'old' / 'knowledge.sqlite3').unlink()
        failed = self.cli('sql', '--store', self.store, '--selection', selection_path,
                          '--query', 'SELECT 1', success=False)
        self.assertEqual(failed['code'], 'pinned_unavailable')

    def test_missing_or_corrupt_explicit_database_uses_only_newer_same_context_with_notice(self):
        self.build('old')
        self.change_description('New publication rule')
        self.build('new')
        for damage in ('missing', 'corrupt'):
            with self.subTest(damage=damage):
                database = self.store / 'old' / 'knowledge.sqlite3'
                if damage == 'missing':
                    database.unlink()
                else:
                    database.write_bytes(b'not sqlite')
                result = self.cli('sql', '--store', self.store, '--snapshot-id', 'old',
                                  '--query', 'SELECT source_description FROM covenants')
                self.assertEqual(result['rows'], [['New publication rule']])
                self.assertEqual((result['requested_snapshot_id'], result['actual_snapshot_id']), ('old', 'new'))
                self.assertEqual(result['selection_reason'], 'requested_snapshot_invalid')
                self.assertIn('snapshot_replaced', [item['code'] for item in result['warnings']])

    def test_unavailable_is_distinct_from_successful_empty_query(self):
        self.build('only')
        empty = self.cli('sql', '--store', self.store, '--season', 'act3autochess',
                         '--sequence', 'V3_1', '--query', 'SELECT name FROM covenants WHERE 0')
        self.assertEqual((empty['status'], empty['rows']), ('ok', []))
        (self.store / 'only' / 'knowledge.sqlite3').unlink()
        unavailable = self.select(success=False)
        self.assertEqual(unavailable['availability'], 'unavailable')
        self.assertEqual(unavailable['code'], 'knowledge_unavailable')
        self.assertNotIn('rows', unavailable)
        explicit = self.select('--snapshot-id', 'only', success=False)
        self.assertEqual(explicit['availability'], 'unavailable')
        self.assertEqual(explicit['requested_snapshot_id'], 'only')
        self.assertIsNone(explicit['actual_snapshot_id'])

    def test_missing_public_operator_view_is_invalid_even_if_database_hash_is_refreshed(self):
        self.build('broken-view')
        database = self.store / 'broken-view' / 'knowledge.sqlite3'
        with closing(sqlite3.connect(database)) as connection, connection:
            connection.execute('DROP VIEW operator_forms')
        path = self.store / 'broken-view' / 'manifest.json'
        manifest = json.loads(path.read_text(encoding='utf-8'))
        manifest['database_sha256'] = hashlib.sha256(database.read_bytes()).hexdigest()
        path.write_text(json.dumps(manifest), encoding='utf-8')
        result = self.select('--snapshot-id', 'broken-view', success=False)
        self.assertEqual(result['code'], 'snapshot_invalid')

    def test_default_and_replacement_exclude_cross_context_incompatible_corrupt_and_pending(self):
        self.build('good')
        self.build('old')
        self.build_context('other-season', 'another-season', 'V3_1')
        self.build_context('other-sequence', 'act3autochess', 'V3_2')
        self.build('incompatible')
        self.edit_manifest('incompatible', lambda value: value['metadata'].update(sql_interface_version=999))
        self.build('corrupt')
        (self.store / 'corrupt' / 'knowledge.sqlite3').write_bytes(b'corrupt')
        self.build('pending')
        (self.store / 'pending').rename(self.store / '.pending-sqlite-test')
        self.assertEqual(self.select()['actual_snapshot_id'], 'old')
        (self.store / 'old' / 'knowledge.sqlite3').unlink()
        failed = self.select('--snapshot-id', 'old', success=False)
        self.assertEqual(failed['availability'], 'unavailable')
        self.assertIsNone(failed['actual_snapshot_id'])
        self.assertEqual(self.select()['actual_snapshot_id'], 'good')

    def test_missing_manifest_or_required_metadata_never_guesses_replacement_context_or_order(self):
        self.build('old')
        self.build('new')
        original = (self.store / 'old' / 'manifest.json').read_bytes()
        (self.store / 'old' / 'knowledge.sqlite3').unlink()
        for missing in ('manifest', 'season', 'sequence', 'sql_interface_version', 'publication_order'):
            with self.subTest(missing=missing):
                path = self.store / 'old' / 'manifest.json'
                path.write_bytes(original)
                if missing == 'manifest':
                    path.unlink()
                elif missing == 'publication_order':
                    self.edit_manifest('old', lambda value: value.pop('publication_order'))
                else:
                    self.edit_manifest('old', lambda value: value['metadata'].pop(missing))
                failed = self.select('--snapshot-id', 'old', success=False)
                self.assertEqual(failed['availability'], 'unavailable')
                self.assertIsNone(failed['actual_snapshot_id'])

    def test_pin_checks_context_and_hash_and_requires_unambiguous_arguments(self):
        self.build('old')
        selected = self.select()
        path = self.root / 'pin.json'
        for field, value in [('database_sha256', '0' * 64), ('season', 'another-season'),
                             ('sequence', 'V0'), ('sql_interface_version', 999)]:
            with self.subTest(field=field):
                token = dict(selected['selection'], **{field: value})
                path.write_text(json.dumps(token), encoding='utf-8')
                result = self.cli('sql', '--store', self.store, '--selection', path,
                                  '--query', 'SELECT 1', success=False)
                self.assertEqual(result['code'], 'pinned_unavailable')
        path.write_text(json.dumps(selected['selection']), encoding='utf-8')
        result = self.cli('sql', '--store', self.store, '--selection', path,
                          '--query', 'SELECT 1')
        self.assertEqual(result['rows'], [[1]])
        ambiguous = self.cli('sql', '--store', self.store, '--selection', path,
                             '--snapshot-id', 'old', '--query', 'SELECT 1', success=False)
        self.assertIn('cannot be combined', ambiguous['message'])

    def test_malformed_candidate_manifest_does_not_hide_valid_default(self):
        self.build('valid')
        self.build('malformed')
        path = self.store / 'malformed' / 'manifest.json'
        original = path.read_bytes()
        deep_malformed = json.loads(original)
        deep_malformed['record_digests']['tables'] = ['covenants', 'covenant_conditions',
                                                     'covenant_condition_parameters']
        for value in (None, [], {}, {'metadata': []}, deep_malformed):
            with self.subTest(manifest=value):
                path.write_text(json.dumps(value), encoding='utf-8')
                self.assertEqual(self.select()['actual_snapshot_id'], 'valid')

    def test_discovery_reads_only_bounded_authoritative_manifest_prefixes(self):
        self.build('old')
        self.build('new')
        contents = {}
        for identity in ('old', 'new'):
            path = self.store / identity / 'manifest.json'
            manifest = json.loads(path.read_text('utf-8'))
            manifest['record_digests']['padding'] = 'x' * 200000
            path.write_text(json.dumps(manifest, sort_keys=True), encoding='utf-8')
            contents[path] = path.read_bytes()
        reads = []
        class Observed(io.BytesIO):
            def read(self, size=-1):
                value = super().read(size)
                reads.append((size, len(value)))
                return value
        original_open = Path.open
        def observe_open(path, *args, **kwargs):
            if path in contents and args == ('rb',):
                return Observed(contents[path])
            return original_open(path, *args, **kwargs)
        with patch.object(Path, 'open', observe_open), patch.object(selection, 'read_json') as full_read:
            candidates = selection.publications(self.store, 'act3autochess', 'V3_1')
        self.assertEqual([identity for _, identity in candidates], ['new', 'old'])
        self.assertEqual(reads, [(65536, 65536), (65536, 65536)])
        full_read.assert_not_called()

    def test_unusual_layout_falls_back_and_authoritative_order_is_respected(self):
        self.build('old')
        self.build('new')
        read = selection.read_json
        paths = []
        def observe(path):
            paths.append(path)
            return read(path)
        path = self.store / 'new' / 'manifest.json'
        manifest = json.loads(path.read_text('utf-8'))
        manifest['record_digests']['padding'] = 'x' * 200000
        manifest = {'record_digests': manifest.pop('record_digests'), **manifest}
        path.write_text(json.dumps(manifest), encoding='utf-8')
        with patch.object(selection, 'read_json', side_effect=observe):
            candidates = selection.publications(self.store, 'act3autochess', 'V3_1')
        self.assertEqual([identity for _, identity in candidates], ['new', 'old'])
        self.assertEqual(paths, [path])
        self.assertEqual(self.select()['actual_snapshot_id'], 'new')
        self.edit_manifest('old', lambda value: value.update(publication_order=50))
        # The database receipt still binds this publication to order 1. A
        # manifest-only order edit cannot make the old snapshot appear newest.
        self.assertEqual(self.select()['actual_snapshot_id'], 'new')
        self.edit_manifest('old', lambda value: value.update(publication_order=1))
        self.assertEqual(self.select()['actual_snapshot_id'], 'new')


if __name__ == '__main__':
    unittest.main()
