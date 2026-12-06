"""Roster identity must use the complete archived source structure."""
import unittest
from bs4 import BeautifulSoup
from knowledge import extract_operators
from validate_knowledge_sqlite_complete import source_roster_rows

class RosterIdentity(unittest.TestCase):
    def test_full_header_and_database_section_are_required(self):
        for heading, label, accepted in [('干员数据库','预设/原型干员',True),
                                         ('干员数据库','说明',False),
                                         ('说明','预设/原型干员',False)]:
            with self.subTest(heading=heading,label=label):
                soup=BeautifulSoup(f'''<h2>{heading}</h2><table class="wikitable mw-collapsible mw-collapsed"><tbody>
<tr><th>{label}</th><th>盟约</th><th>特质</th></tr>
<tr><td><a title="One">One</a></td><td>Example</td><td><div style="position:absolute">Type</div>Trait</td></tr>
</tbody></table>''','html.parser')
                table=soup.find('table')
                if accepted:
                    self.assertIn('One',extract_operators(soup,['One'],{id(table):1}))
                    self.assertTrue(list(source_roster_rows(soup)))
                else:
                    with self.assertRaises(ValueError):
                        extract_operators(soup,['One'],{id(table):1})
                    self.assertEqual(list(source_roster_rows(soup)),[])

class PublicRosterRejection(unittest.TestCase):
    def test_mislabelled_roster_cannot_publish_complete(self):
        from test_knowledge_sqlite_complete import CompleteKnowledgeCLI
        for header in ('说明', '干员'):
            with self.subTest(header=header):
                f=CompleteKnowledgeCLI(); f.setUp(); self.addCleanup(f.doCleanups)
                path=f.root/'wiki.html'
                path.write_text(path.read_text('utf-8').replace('预设/原型干员',header),encoding='utf-8')
                f.refresh_hashes()
                result=f.build('bad-roster',success=False)
                self.assertEqual(result['code'],'build_rejected')
                self.assertFalse((f.store/'bad-roster').exists())

    def test_independent_link_audit_rejects_mislabelled_roster(self):
        from test_knowledge_ski02_audit_gate import AuditSourceLinks
        f=AuditSourceLinks(); f.setUp(); self.addCleanup(f.doCleanups)
        f.soup.find_all('th')[0].string='说明'
        with self.assertRaisesRegex(AssertionError,'source roster row'):
            f.verify()

if __name__=='__main__': unittest.main()
