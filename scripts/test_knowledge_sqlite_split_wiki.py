"""Split Wiki pages: covenant cards and the operator roster come from separate fixed sources."""
import unittest

import test_knowledge_sqlite_operators as operators

COVENANT_PAGE = 'https://example.invalid/covenants.html'
ROSTER_PAGE = 'https://example.invalid/roster.html'


class SplitWikiCLI(operators.OperatorKnowledgeCLI):
    """Rerun the operator contract with the 2026-12 PRTS layout: two pages, roster tables not collapsed."""
    roster_file = 'roster.html'

    def setUp(self):
        super().setUp()
        html = (self.root / 'wiki.html').read_text('utf-8')
        cards, roster = html.split('<h2>干员数据库</h2>')
        roster = roster.replace('mw-collapsible mw-collapsed', 'mw-collapsible')
        (self.root / 'wiki.html').write_text(cards, encoding='utf-8')
        (self.root / 'roster.html').write_text('<h2>干员数据库</h2>' + roster, encoding='utf-8')
        wiki = self.bundle['sources'][0]
        wiki.update(kind='wiki_covenant_html', url=COVENANT_PAGE)
        self.bundle['sources'].append(dict(wiki, source_id='roster', kind='wiki_roster_html',
                                           path='roster.html', url=ROSTER_PAGE))
        self.refresh_hashes()

    def test_each_record_links_to_the_page_that_carries_it(self):
        self.build()
        self.assertEqual(self.query("SELECT source_id, role FROM covenant_sources WHERE source_id<>'activity'")['rows'],
                         [['wiki', 'complete_effect_text']])
        self.assertEqual(self.query("SELECT source_id, role FROM operator_sources WHERE role='roster_and_trait_text'")['rows'],
                         [['roster', 'roster_and_trait_text']])
        self.assertEqual(self.query('SELECT DISTINCT source_id FROM operator_wiki_traits')['rows'], [['roster']])
        self.assertEqual(self.query('SELECT segment_index, source_text FROM operator_wiki_traits ORDER BY 1')['rows'],
                         [[1, 'Conditional +1'], [2, 'Conditional +2']])
        self.assertEqual(self.query("SELECT kind FROM sources WHERE source_id IN ('wiki','roster') ORDER BY kind")['rows'],
                         [['wiki_covenant_html'], ['wiki_roster_html']])

    def test_each_wiki_role_needs_exactly_one_page(self):
        roster = self.bundle['sources'].pop()
        self.save_bundle()
        self.assertIn('Wiki roster source', self.build('no-roster', success=False)['message'])
        self.bundle['sources'].append(roster)
        self.bundle['sources'].append(dict(roster, source_id='roster2'))
        self.save_bundle()
        self.assertIn('more than one Wiki source', self.build('two-rosters', success=False)['message'])
        self.bundle['sources'].pop()
        self.bundle['sources'].append(dict(roster, source_id='single', kind='wiki_html'))
        self.save_bundle()
        self.assertIn('more than one Wiki source', self.build('mixed', success=False)['message'])
        for snapshot in ('no-roster', 'two-rosters', 'mixed'):
            self.assertFalse((self.store / snapshot).exists())


if __name__ == '__main__':
    unittest.main()
