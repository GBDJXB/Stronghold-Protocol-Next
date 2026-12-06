# Fixed-source effect fixtures

These five effect rows are exact byte slices of the archived PRTS record page,
revision 450448. `provenance.json` records the original source hashes, byte ranges,
URLs and fragment hashes. `activity-bonds.json` contains the corresponding five
unaltered bond values, reserialized from the fixed activity JSON.

`expected.json` is a manual transcription of visible text and explicitly labelled
SP, funds and layer facts. It was written by reading the rows, without calling the
importer or deriving expectations from its output. The hidden tooltip prose is
preserved in the HTML fixtures but absent from the transcribed visible text.
In particular, the visible terms 迟钝 and 隐匿 remain part of the rule.

Tests assemble synthetic headings, empty member rows and an activity container
around these real excerpts. This is a partial effect regression, not operator,
membership, full-snapshot or current-client acceptance. Sources remain attributed
to PRTS and the game data to Arknights/Hypergryph; the fixture does not assert a
new license over upstream content. No network or external workspace is needed.

Run from the repository root:

```powershell
python -B -X utf8 -m unittest discover -s scripts -p test_knowledge_fixed_sources.py -v
```

The default knowledge gate discovers these tests. For a local sensitivity check,
the test-only `KNOWLEDGE_FIXED_MUTANT` environment variable accepts `hidden` or
`parameters`. It injects the former hidden-text behavior or removes explicit
parameter extraction inside a fresh CLI process; the corresponding oracle test
must fail. Production source files are not edited by this check.
