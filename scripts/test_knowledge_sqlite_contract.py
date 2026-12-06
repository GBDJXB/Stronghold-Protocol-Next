"""Validate the interface independently from publication-provided business digests."""
from contextlib import closing
import hashlib
import json
import sqlite3
import unittest

import test_knowledge_sqlite as fixtures


class SQLitePublicContract(unittest.TestCase):
    setUp = fixtures.SQLiteKnowledgeCLI.setUp
    save_bundle = fixtures.SQLiteKnowledgeCLI.save_bundle
    cli = fixtures.SQLiteKnowledgeCLI.cli
    build = fixtures.SQLiteKnowledgeCLI.build
    query = fixtures.SQLiteKnowledgeCLI.query

    def mutate_publication(self, snapshot, sql, remove_digest_table=None):
        directory = self.store / snapshot
        database = directory / 'knowledge.sqlite3'
        with closing(sqlite3.connect(database)) as connection:
            connection.executescript(sql)
            connection.commit()
        path = directory / 'manifest.json'
        manifest = json.loads(path.read_text(encoding='utf-8'))
        manifest['database_sha256'] = hashlib.sha256(database.read_bytes()).hexdigest()
        if remove_digest_table:
            manifest['record_digests']['tables'].pop(remove_digest_table)
        path.write_text(json.dumps(manifest), encoding='utf-8')

    def test_partial_interface_keeps_all_public_relations_even_without_operators(self):
        self.build()
        result = self.query('SELECT COUNT(*) FROM operator_forms')
        self.assertEqual(result['rows'], [[0]])
        self.assertEqual(self.query('SELECT COUNT(*) FROM covenant_sources')['rows'], [[2]])

    def test_missing_provenance_relation_is_rejected_before_any_sql(self):
        self.build()
        self.mutate_publication('sqlite-one', 'DROP TABLE covenant_sources')
        result = self.query('SELECT 1', success=False)
        self.assertEqual(result['code'], 'snapshot_invalid')
        self.assertIn('covenant_sources', result['message'])

    def test_missing_provenance_column_is_rejected_before_any_sql(self):
        self.build()
        self.mutate_publication('sqlite-one',
                                'ALTER TABLE source_limitations RENAME COLUMN limitation TO wrong_name')
        result = self.query('SELECT 1', success=False)
        self.assertEqual(result['code'], 'snapshot_invalid')
        self.assertIn('source_limitations', result['message'])

    def test_manifest_cannot_omit_a_public_business_relation_from_validation(self):
        self.build()
        self.mutate_publication('sqlite-one', 'DROP TABLE effect_parameters', 'effect_parameters')
        result = self.query('SELECT 1', success=False)
        self.assertEqual(result['code'], 'snapshot_invalid')
        self.assertIn('effect_parameters', result['message'])

    def test_manifest_cannot_hide_a_missing_public_view(self):
        self.build()
        self.mutate_publication('sqlite-one', 'DROP VIEW operator_forms', 'operator_form_records')
        result = self.query('SELECT 1', success=False)
        self.assertEqual(result['code'], 'snapshot_invalid')
        self.assertIn('operator_forms', result['message'])

    def test_default_selection_skips_broken_public_contract(self):
        self.build('old')
        self.build('new')
        self.mutate_publication('new', 'DROP TABLE covenant_sources')
        selected = self.cli('select', '--store', self.store, '--season', 'act3autochess',
                            '--sequence', 'V3_1')
        self.assertEqual(selected['actual_snapshot_id'], 'old')
