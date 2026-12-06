"""Malformed nesting is isolated in full discovery and fixed references too."""
import unittest

import knowledge_sqlite_selection as selection
import test_knowledge_sqlite as fixtures


class SKI02Selection(unittest.TestCase):
    setUp = fixtures.SQLiteKnowledgeCLI.setUp
    save_bundle = fixtures.SQLiteKnowledgeCLI.save_bundle
    cli = fixtures.SQLiteKnowledgeCLI.cli
    build = fixtures.SQLiteKnowledgeCLI.build

    def test_full_scan_skips_recursively_nested_bad_manifest(self):
        self.build('valid')
        directory = self.store/'deep'
        directory.mkdir()
        (directory/'manifest.json').write_text('{"a":'+'['*10000+'0'+']'*10000+'}',
                                               encoding='utf-8')
        self.assertEqual(selection.publications(self.store, 'act3autochess', 'V3_1',
                                                 use_prefix=False), [(1, 'valid')])

    def test_deep_pinned_reference_preserves_unavailable_error_contract(self):
        token = self.root/'selection.json'
        token.write_text('{"a":'+'['*10000+'0'+']'*10000+'}', encoding='utf-8')
        result = self.cli('select', '--store', self.store, '--selection', token, success=False)
        self.assertEqual(result['code'], 'pinned_unavailable')


if __name__ == '__main__':
    unittest.main()
