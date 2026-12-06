"""Offline SQLite publication and read-only CLI; JSON archives remain separate."""
import argparse
from contextlib import closing, contextmanager
from datetime import date, datetime
import hashlib
import json
from pathlib import Path
import re
import shutil
import sqlite3
import tempfile

from knowledge import read_json, require
from knowledge_snapshot_ids import valid_snapshot_id
from knowledge_sqlite_contract import ENTITY_TABLES, REFERENCE_TABLES, IDENTITY_FIELDS, identity_namespace, identity_scope
from knowledge_sqlite_content import CONTENT_VERSION, SQL_INTERFACE_VERSION, WIKI_ROLES, create_content


MAX_PUBLICATION_ORDER = (1 << 63) - 1


class KnowledgeError(ValueError):
    def __init__(self, code, message):
        super().__init__(message)
        self.code = code


def digest(raw):
    return hashlib.sha256(raw).hexdigest()


def canonical(value):
    return json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(',', ':'),
                      allow_nan=False)


def record_digests(connection, metadata):
    """Summarize business records and their owned relationship closure, never provenance timing."""
    connection.row_factory = sqlite3.Row
    excluded = {'snapshot_metadata', 'coverage', 'sources', 'source_limitations',
                'publication_receipt'}
    tables, rows, keys = {}, {}, {}
    for (name,) in connection.execute("SELECT name FROM sqlite_master WHERE type='table' ORDER BY name"):
        if name in excluded or name.startswith('sqlite_') or name.endswith('_sources'):
            continue
        quoted = '"' + name.replace('"', '""') + '"'
        info = connection.execute(f'PRAGMA table_info({quoted})').fetchall()
        tables[name] = [column['name'] for column in info]
        keys[name] = [column['name'] for column in sorted(info, key=lambda c: c['pk']) if column['pk']]
        # Source labels and DOM positions are audit links, not gameplay rules.
        rows[name] = [{key: value for key, value in dict(row).items() if key not in ('source_id', 'locator')}
                      for row in connection.execute(f'SELECT * FROM {quoted}')]
    entities = {'covenant': {}, 'operator': {}, 'form': {}}
    identities = {'entities': {kind: {} for kind in entities}, 'relations': {}}
    def identity_for(table, row):
        return {'table': table, 'namespace': identity_namespace(table, row),
                'scope': identity_scope(row, metadata),
                **{key: row[key] for key in sorted(IDENTITY_FIELDS) if key in row}}

    references = {}
    reference_tables = {}
    for key, table in REFERENCE_TABLES.items():
        references[key] = {row[key]: row for row in rows.get(table, [])}
        reference_tables[key] = table

    def linked_identity(table, row):
        return {'record': identity_for(table, row), **{
            key: linked_identity(reference_tables[key], records_by_id[row[key]])
            for key, records_by_id in references.items() if reference_tables[key] != table and
            key in row and row[key] in records_by_id}}
    for kind, (table, identity) in ENTITY_TABLES.items():
        for entity in rows.get(table, []):
            if identity not in entity:
                continue
            # Owner expansion follows identity links in both directions. Do not expand
            # covenant/member edges into unrelated members of the same covenant.
            owned = {identity: {entity[identity]}}
            if kind == 'operator':
                owned['form_id'] = {r['form_id'] for r in rows.get('operator_form_records', [])
                                    if r.get('operator_id') == entity[identity]}
            if kind == 'form' and entity.get('operator_id') is not None:
                owned['operator_id'] = {entity['operator_id']}
            if kind == 'covenant':
                owned['form_id'] = {r['form_id'] for name in ('form_memberships', 'gain_targets')
                                    for r in rows.get(name, [])
                                    if r.get('covenant_id') == entity[identity]}
                owned['operator_id'] = {r['operator_id'] for r in rows.get('operator_form_records', [])
                                        if r.get('form_id') in owned['form_id']}
            selected = {}
            for name, records in rows.items():
                # A form's operator identity is a dependency, not permission to
                # import its sibling form's records into the local digest.
                selected[name] = []
                for record in records:
                    linked = (record.get('form_id') in owned['form_id']
                              if kind == 'form' and 'form_id' in record
                              else any(record.get(key) in ids
                                       for key, ids in owned.items() if key in record))
                    if not linked:
                        continue
                    # A covenant owns its own clause, applicability and member edges.
                    # Other covenants linked through the same forms are dependencies of
                    # those forms/operators, not of this covenant entity.
                    if kind == 'covenant' and record.get('covenant_id') not in (None, entity[identity]):
                        continue
                    selected[name].append(record)
            covenant_ids = {r['covenant_id'] for records in selected.values() for r in records
                            if r.get('covenant_id') is not None}
            states = {r['form_state'] for r in rows.get('operator_form_records', [])
                      if r['form_id'] in owned.get('form_id', set())}
            if kind in ('operator', 'form'):
                covenant_ids.update(r['covenant_id'] for r in rows.get('covenant_applicability', [])
                                    if r['membership_mode'] == 'rule' and
                                    (r['eligible_form_state'] is None or
                                     r['eligible_form_state'] in states))
            # Include every covenant-owned relation, including new clause, parameter,
            # applicability and resource tables, without importing other member forms.
            dependent_covenants = ({entity[identity]} if kind == 'covenant' else covenant_ids)
            for name, records in rows.items():
                if 'covenant_id' in tables[name] and not any(
                        key in tables[name] for key in ('form_id', 'operator_id', 'trait_id')):
                    selected[name] = [r for r in records if r['covenant_id'] in dependent_covenants]
                elif name == 'resources':
                    selected[name] = [r for r in records if r in selected[name] or
                                      r.get('covenant_id') in dependent_covenants]
            # Child records can refer to traits, gain rules, resources or conditions by
            # stable identities rather than repeat the owner. Expand those dependencies.
            dependency_keys = {'trait_id', 'gain_id', 'condition_id', 'resource_id', 'rule_id'}
            changed = True
            while changed:
                changed = False
                dependencies = {key: {r[key] for records in selected.values() for r in records
                                      if key in r and r[key] is not None} for key in dependency_keys}
                for name, records in rows.items():
                    for record in records:
                        if any(key in record for key in ('form_id', 'operator_id', 'covenant_id')):
                            continue
                        if record not in selected[name] and any(record.get(key) in values
                              for key, values in dependencies.items() if key in record):
                            selected[name].append(record)
                            changed = True
            payload = {name: sorted(records, key=canonical) for name, records in selected.items() if records}
            entities[kind][str(entity[identity])] = digest(canonical(payload).encode('utf-8'))
            identities['entities'][kind][str(entity[identity])] = linked_identity(table, entity)
    relations = {name: {canonical([row[key] for key in keys[name]]): digest(canonical(row).encode('utf-8'))
                        for row in records} for name, records in rows.items() if keys[name]}
    for name, records in rows.items():
        if keys[name]:
            identities['relations'][name] = {
                canonical([row[key] for key in keys[name]]): linked_identity(name, row)
                for row in records}
    return {'schema': 'public-relational-records-v5',
            'applicability': {key: metadata[key] for key in ('season', 'sequence')},
            'tables': tables, 'primary_keys': keys, 'entities': entities,
            'relations': relations, 'identities': identities}


def publication_receipt_required(manifest):
    try:
        return int(manifest.get('importer_content_version')) >= 8
    except (TypeError, ValueError):
        return False


def write_publication_receipt(database, snapshot_id, publication_order):
    """Bind a manifest's order to the database bytes without adding a public column."""
    with closing(sqlite3.connect(database)) as connection:
        with connection:
            connection.execute(f'''CREATE TABLE IF NOT EXISTS publication_receipt (
                snapshot_id TEXT PRIMARY KEY CHECK(length(snapshot_id)>0),
                publication_order INTEGER NOT NULL UNIQUE
                    CHECK(publication_order>0 AND publication_order<{MAX_PUBLICATION_ORDER}))''')
            connection.execute('INSERT INTO publication_receipt VALUES (?,?)',
                               (snapshot_id, publication_order))


def validate_publication_receipt(connection, manifest):
    """Require current publications to prove their order; verify optional legacy receipts."""
    exists = connection.execute(
        "SELECT 1 FROM sqlite_master WHERE type='table' AND name='publication_receipt'"
    ).fetchone()
    required = publication_receipt_required(manifest)
    require(exists is not None or not required,
            'missing publication order receipt')
    if exists is None:
        return
    rows = connection.execute(
        'SELECT snapshot_id,publication_order FROM publication_receipt'
    ).fetchall()
    require([tuple(row) for row in rows] ==
            [(manifest['metadata']['snapshot_id'], manifest['publication_order'])],
            'publication order receipt mismatch')


def publish(stage, destination, manifest):
    """Serialize publication; OS-managed SQLite locks cannot become abandoned lockfiles."""
    with closing(sqlite3.connect(destination.parent / '.publication.sqlite3', timeout=30)) as catalog:
        with catalog:
            catalog.execute('CREATE TABLE IF NOT EXISTS publication_sequence (singleton INTEGER PRIMARY KEY, value INTEGER NOT NULL)')
            catalog.execute('BEGIN IMMEDIATE')
            require(not destination.exists(), 'snapshot_id already exists')
            row = catalog.execute('SELECT value FROM publication_sequence WHERE singleton=1').fetchone()
            previous = row[0] if row else 0
            require(type(previous) is int and 0 <= previous < MAX_PUBLICATION_ORDER,
                    'publication sequence exhausted or invalid')
            verified, claimed, retained = set(), set(), False
            # A crash after directory rename but before catalog commit is recovered from
            # immutable manifests. Pending directories never participate in discovery.
            for directory in destination.parent.iterdir():
                if not directory.is_dir() or directory.name.startswith('.'):
                    continue
                try:
                    published = read_json(directory / 'manifest.json')
                    metadata = published.get('metadata') if type(published) is dict else None
                    order = published.get('publication_order') if type(published) is dict else None
                    is_publication = (type(published) is dict and
                                      type(published.get('format_version')) is int and
                                      published['format_version'] == 1 and
                                      type(metadata) is dict and
                                      metadata.get('snapshot_id') == directory.name and
                                      metadata.get('content_version') == directory.name and
                                      type(order) is int and 0 < order < MAX_PUBLICATION_ORDER)
                    if is_publication and order > previous:
                        retained = True
                        claimed.add(order)
                        # A retained manifest alone cannot attest to publication.
                        # Current databases bind order to their bytes; legacy databases
                        # remain readable through the compatibility path.
                        with load_valid_snapshot(destination.parent, directory.name) as opened:
                            if opened['manifest']['publication_order'] == order:
                                verified.add(order)
                except (OSError, ValueError, TypeError, RecursionError):
                    continue
            if row is None:
                if verified:
                    limit = max(verified)
                    require(len(verified) == limit and min(verified) == 1,
                            'publication sequence cannot be verified from noncontiguous snapshots')
                    previous = limit
                else:
                    require(not retained,
                            'publication sequence unavailable without catalog or verifiable snapshot receipt')
                    previous = 0
            else:
                # A serialized publisher can leave the next consecutive directory
                # visible before catalog commit, not an arbitrary jump in order.
                while previous + 1 in verified:
                    previous += 1
            next_order = previous + 1
            # Even a detached manifest reserves its claimed number. Skip only an
            # occupied cursor; an isolated outlier cannot consume the whole range.
            used = claimed | verified
            while next_order in used:
                next_order += 1
            require(next_order < MAX_PUBLICATION_ORDER, 'publication sequence exhausted')
            manifest['publication_order'] = next_order
            write_publication_receipt(stage / 'knowledge.sqlite3', manifest['metadata']['snapshot_id'],
                                      next_order)
            manifest['database_sha256'] = digest((stage / 'knowledge.sqlite3').read_bytes())
            (stage / 'manifest.json').write_text(json.dumps(manifest, ensure_ascii=False, sort_keys=True,
                                                            indent=2) + '\n', encoding='utf-8')
            catalog.execute('INSERT OR REPLACE INTO publication_sequence VALUES (1,?)', (next_order,))
            stage.rename(destination)

def validate_source_acquisition(source, legacy=False):
    """Apply the same acquisition and limitation types at publication and read-back."""
    acquired_at = source['acquired_at']
    acquired_date = source.get('acquired_date')
    note = source.get('acquisition_note')
    require(acquired_date is None or (type(acquired_date) is str and
            (legacy and bool(date.fromisoformat(acquired_date)) or
             date.fromisoformat(acquired_date).isoformat() == acquired_date)),
            'invalid source acquired_date')
    require(note is None or type(note) is str and (bool(note.strip()) or legacy and acquired_at is not None),
            'invalid source acquisition_note')
    if acquired_at is None:
        require(acquired_date is not None, 'unknown acquisition time requires acquired_date')
        require(note is not None, 'unknown acquisition time requires acquisition_note')
    else:
        require(type(acquired_at) is str and
                datetime.fromisoformat(acquired_at.replace('Z', '+00:00')).tzinfo is not None,
                'acquired_at requires timezone')
    limitations = source['limitations']
    require(type(limitations) is list and bool(limitations) and
            all(type(item) is str and bool(item.strip()) for item in limitations),
            'explicit source limitations must be a nonempty text list')


def load_bundle(manifest_path):
    bundle = read_json(manifest_path)
    require(type(bundle.get('format_version')) is int and bundle['format_version'] == 1,
            'unsupported source bundle format_version')
    app = bundle['applicability']
    require(set(app) == {'season', 'sequence', 'client_build'}, 'invalid applicability fields')
    require(all(type(app[key]) is str and bool(app[key].strip()) for key in ('season', 'sequence')),
            'season and sequence required')
    require(app['client_build'] is None or type(app['client_build']) is str,
            'client_build must be explicit text or null')
    coverage = bundle['coverage']
    require(coverage['scope'] in ('partial', 'complete'), 'invalid coverage scope')
    ids = coverage['covenant_ids']
    require(type(ids) is list and bool(ids) and all(type(i) is str and bool(i) for i in ids)
            and len(ids) == len(set(ids)), 'nonempty unique covenant_ids required')
    sources = bundle['sources']
    require(type(sources) is list and bool(sources), 'sources required')
    materials = {}
    for source in sources:
        source_id = source['source_id']
        require(type(source_id) is str and re.fullmatch(r'[A-Za-z0-9_-]{1,64}', source_id)
                and source_id not in materials, 'invalid or duplicate source_id')
        require(source['kind'] in (*WIKI_ROLES, 'activity_json', 'character_json', 'char_patch_json'),
                'unsupported source kind')
        for field in ('path', 'url', 'attribution'):
            require(type(source[field]) is str and bool(source[field].strip()), f'missing source {field}')
        require(source['url'].startswith(('https://', 'http://')), 'source URL required')
        validate_source_acquisition(source)
        revision = source['revision']
        require(revision is None or type(revision) in (str, int), 'invalid source revision')
        path = Path(source['path'])
        raw = (path if path.is_absolute() else manifest_path.parent / path).read_bytes()
        require(type(source['sha256']) is str and re.fullmatch('[a-f0-9]{64}', source['sha256'])
                and digest(raw) == source['sha256'], f'{source_id}: source SHA256 mismatch')
        if source['kind'] in WIKI_ROLES:
            revisions = re.findall(r'"wgRevisionId"\s*:\s*(\d+)', raw.decode('utf-8'))
            require(len(revisions) <= 1, 'ambiguous Wiki revision')
            require(source['revision'] == (int(revisions[0]) if revisions else None),
                    'Wiki revision contradicts fixed source')
        materials[source_id] = raw
    return bundle, materials


def create_metadata(connection, metadata, bundle, sources):
    connection.executescript('''
        PRAGMA foreign_keys=ON;
        CREATE TABLE snapshot_metadata (
            snapshot_id TEXT PRIMARY KEY, season TEXT NOT NULL, sequence TEXT NOT NULL,
            client_build TEXT, content_version TEXT NOT NULL, sql_interface_version INTEGER NOT NULL,
            bundle_format_version INTEGER NOT NULL);
        CREATE TABLE coverage (scope TEXT NOT NULL, covenants_complete INTEGER NOT NULL,
            operators_complete INTEGER NOT NULL, forms_complete INTEGER NOT NULL,
            members_complete INTEGER NOT NULL, traits_complete INTEGER NOT NULL,
            resources_complete INTEGER NOT NULL);
        CREATE TABLE sources (source_id TEXT PRIMARY KEY, kind TEXT NOT NULL, url TEXT NOT NULL,
            acquired_at TEXT, acquired_date TEXT, acquisition_note TEXT, sha256 TEXT NOT NULL, revision TEXT,
            attribution TEXT NOT NULL, evidence_path TEXT NOT NULL);
        CREATE TABLE source_limitations (source_id TEXT NOT NULL REFERENCES sources,
            limitation_index INTEGER NOT NULL, limitation TEXT NOT NULL,
            PRIMARY KEY(source_id, limitation_index));
    ''')
    connection.execute('INSERT INTO snapshot_metadata VALUES (?,?,?,?,?,?,?)',
                       tuple(metadata[key] for key in ('snapshot_id', 'season', 'sequence', 'client_build',
                             'content_version', 'sql_interface_version', 'bundle_format_version')))
    connection.execute('INSERT INTO coverage VALUES (?,?,?,?,?,?,?)', ('partial', 0, 0, 0, 0, 0, 0))
    for source in sources:
        connection.execute('INSERT INTO sources VALUES (?,?,?,?,?,?,?,?,?,?)',
                           tuple(source.get(key) for key in ('source_id', 'kind', 'url', 'acquired_at',
                                 'acquired_date', 'acquisition_note', 'sha256', 'revision', 'attribution', 'evidence_path')))
        connection.executemany('INSERT INTO source_limitations VALUES (?,?,?)',
                               [(source['source_id'], i, limitation)
                                for i, limitation in enumerate(source['limitations'])])


def build(args):
    require(valid_snapshot_id(args.snapshot_id), 'invalid snapshot_id')
    bundle, materials = load_bundle(args.manifest)
    declared_coverage = dict(bundle['coverage'])
    metadata = dict(snapshot_id=args.snapshot_id, **bundle['applicability'],
                    content_version=args.snapshot_id, sql_interface_version=SQL_INTERFACE_VERSION,
                    bundle_format_version=bundle['format_version'])
    args.store.mkdir(parents=True, exist_ok=True)
    destination = args.store / args.snapshot_id
    require(not destination.exists(), 'snapshot_id already exists')
    stage = Path(tempfile.mkdtemp(prefix='.pending-sqlite-', dir=args.store))
    try:
        (stage / 'evidence').mkdir()
        sources = []
        for index, source in enumerate(bundle['sources']):
            source = dict(source)
            suffix = '.html' if source['kind'] in WIKI_ROLES else '.json'
            # Ordinals avoid case aliases and Windows device names without changing source identity.
            source['evidence_path'] = f'evidence/source-{index:04d}{suffix}'
            (stage / source['evidence_path']).write_bytes(materials[source['source_id']])
            sources.append(source)
        db = stage / 'knowledge.sqlite3'
        connection = sqlite3.connect(db)
        try:
            with connection:
                create_metadata(connection, metadata, bundle, sources)
                create_content(connection, bundle, materials)
                cursor = connection.execute('SELECT * FROM coverage')
                columns = [column[0] for column in cursor.description]
                rows = cursor.fetchall()
                require(len(rows) == 1, 'invalid build coverage metadata')
                actual_coverage = dict(zip(columns, rows[0]))
                for field, value in actual_coverage.items():
                    if field in declared_coverage:
                        declared = declared_coverage[field]
                        require(type(declared) is type(value) and declared == value,
                                f'coverage declaration differs from verified content: {field}')
                coverage = {**declared_coverage, **actual_coverage}
                require(not connection.execute('PRAGMA foreign_key_check').fetchall(), 'broken source relationships')
                require(connection.execute('PRAGMA integrity_check').fetchone() == ('ok',), 'invalid database')
                summaries = record_digests(connection, metadata)
        finally:
            connection.close()
        manifest = {'format_version': 1, 'metadata': metadata, 'coverage': coverage,
                    'sources': sources, 'database_sha256': digest(db.read_bytes()),
                    'importer_content_version': CONTENT_VERSION, 'record_digests': summaries}
        publish(stage, destination, manifest)
    finally:
        if stage.exists():
            shutil.rmtree(stage)
    return {'status': 'built', 'snapshot_id': args.snapshot_id, 'metadata': metadata,
            'coverage': coverage}


@contextmanager
def load_valid_snapshot(store, snapshot_id):
    """Open one immutable publication once; caller owns the fixed selection for this use."""
    require(valid_snapshot_id(snapshot_id), 'invalid snapshot_id')
    directory = store / snapshot_id
    if not directory.is_dir():
        raise KnowledgeError('snapshot_missing', f'snapshot_id not found: {snapshot_id}')
    connection = None
    try:
        manifest = read_json(directory / 'manifest.json')
        metadata = manifest['metadata']
        version = metadata['sql_interface_version']
        if type(version) is not int or version != SQL_INTERFACE_VERSION:
            raise KnowledgeError('interface_unsupported', 'unsupported SQL interface version')
        require(type(manifest['format_version']) is int and manifest['format_version'] == 1,
                'unsupported snapshot manifest')
        require(metadata['snapshot_id'] == snapshot_id and metadata['content_version'] == snapshot_id,
                'inconsistent snapshot identity')
        for field in ('snapshot_id', 'season', 'sequence', 'content_version'):
            require(type(metadata[field]) is str and bool(metadata[field].strip()),
                    f'invalid snapshot {field}')
        require(type(manifest['publication_order']) is int and 0 < manifest['publication_order'] < MAX_PUBLICATION_ORDER,
                'invalid publication order')
        db = directory / 'knowledge.sqlite3'
        require(digest(db.read_bytes()) == manifest['database_sha256'], 'database SHA256 mismatch')
        connection = sqlite3.connect(f'{db.resolve().as_uri()}?mode=ro', uri=True)
        require(connection.execute('PRAGMA integrity_check').fetchone() == ('ok',), 'database integrity check failed')
        require(not connection.execute('PRAGMA foreign_key_check').fetchall(), 'broken database relationships')
        connection.row_factory = sqlite3.Row
        from knowledge_sqlite_contract import validate_public_schema
        validate_public_schema(connection, version)
        validate_publication_receipt(connection, manifest)
        public_schema = manifest['record_digests']['tables']
        require(all(name in public_schema for name in ('covenants', 'covenant_conditions',
                    'covenant_condition_parameters')), 'missing public schema contract')
        for name, columns in public_schema.items():
            quoted = '"' + name.replace('"', '""') + '"'
            actual_columns = [row['name'] for row in connection.execute(f'PRAGMA table_info({quoted})')]
            require(actual_columns == columns, f'missing or inconsistent public relation: {name}')
        actual = [dict(row) for row in connection.execute('SELECT * FROM snapshot_metadata')]
        require(actual == [metadata], 'database metadata differs from manifest')
        coverage_rows = [dict(row) for row in connection.execute('SELECT * FROM coverage')]
        require(len(coverage_rows) == 1, 'invalid coverage metadata')
        coverage = coverage_rows[0]
        declared = manifest['coverage']
        require(coverage['scope'] == declared['scope'], 'database coverage differs from manifest')
        for field, value in coverage.items():
            if field.endswith('_complete'):
                require(type(value) is int and value in (0, 1) and value == declared.get(field, 0),
                        'database completeness differs from manifest')
        sources = [dict(row) for row in connection.execute('SELECT * FROM sources ORDER BY source_id')]
        expected = []
        expected_limitations = []
        for source in manifest['sources']:
            legacy = str(manifest.get('importer_content_version')) in ('1','2','3','4','5','6')
            validate_source_acquisition(source, legacy=legacy)
            expected.append({key: (str(source[key]) if key == 'revision' and source.get(key) is not None
                                   else source.get(key)) for key in sources[0]})
            expected_limitations.extend((source['source_id'], index, limitation)
                                        for index, limitation in enumerate(source['limitations']))
        require(sources and sources == sorted(expected, key=lambda row: row['source_id']),
                'database sources differ from manifest')
        actual_limitations = [tuple(row) for row in connection.execute(
            'SELECT source_id,limitation_index,limitation FROM source_limitations ORDER BY source_id,limitation_index')]
        require(actual_limitations == sorted(expected_limitations),
                'database source limitations differ from manifest')
        available = True
        for source in sources:
            path = Path(source['evidence_path'])
            require(not path.is_absolute() and '..' not in path.parts and path.parts[0] == 'evidence',
                    'invalid evidence path')
            try:
                available = digest((directory / path).read_bytes()) == source['sha256'] and available
            except OSError:
                available = False
        connection.execute('PRAGMA query_only=ON')
        connection.enable_load_extension(False)
    except KnowledgeError:
        if connection is not None:
            connection.close()
        raise
    except (OSError, ValueError, KeyError, TypeError, IndexError, AttributeError, sqlite3.Error, RecursionError) as error:
        if connection is not None:
            connection.close()
        raise KnowledgeError('snapshot_invalid', str(error)) from error
    try:
        yield {'connection': connection, 'manifest': manifest, 'metadata': metadata,
               'coverage': coverage, 'sources': sources, 'evidence_available': available,
               'warnings': [] if available else [{'code': 'evidence_unavailable',
                   'message': 'Raw source evidence is unavailable or changed; the valid database remains readable.'}]}
    finally:
        connection.close()


def query(args):
    from knowledge_sqlite_selection import open_selected_snapshot
    with open_selected_snapshot(args.store, args.snapshot_id, args.season, args.sequence,
                                args.selection) as (opened, selected):
        connection = opened['connection']
        metadata = opened['metadata']

        def authorize(action, arg1, arg2, database, trigger):
            if action == sqlite3.SQLITE_FUNCTION and str(arg2).lower() == 'load_extension':
                return sqlite3.SQLITE_DENY
            return sqlite3.SQLITE_OK if action in (sqlite3.SQLITE_SELECT, sqlite3.SQLITE_READ,
                sqlite3.SQLITE_FUNCTION, sqlite3.SQLITE_RECURSIVE) else sqlite3.SQLITE_DENY

        connection.set_authorizer(authorize)
        ticks = 0

        def progress():
            nonlocal ticks
            ticks += 1
            return ticks > 10000

        connection.set_progress_handler(progress, 1000)
        try:
            cursor = connection.execute(args.query)
            require(cursor.description is not None, 'query must return columns')
            columns = [column[0] for column in cursor.description]
            fetched = cursor.fetchmany(10001)
            rows = [[{'sqlite_blob_hex': value.hex()} if isinstance(value, bytes) else value
                     for value in row] for row in fetched[:10000]]
        except (sqlite3.Error, ValueError) as error:
            raise KnowledgeError('sql_rejected', str(error)) from error
        return {**selected, 'metadata': metadata,
                'applicability': {key: metadata[key] for key in ('season', 'sequence', 'client_build')},
                'coverage': opened['coverage'], 'sources': opened['sources'],
                'evidence_available': opened['evidence_available'], 'warnings': selected['warnings'],
                'columns': columns, 'rows': rows, 'row_count': len(rows), 'truncated': len(fetched) > 10000}


def main(argv=None):
    from knowledge_sqlite_comparison import compare
    from knowledge_sqlite_selection import select
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    builder = sub.add_parser('sqlite-build')
    builder.add_argument('--manifest', type=Path, required=True)
    reader = sub.add_parser('sql')
    reader.add_argument('--query', required=True)
    selector = sub.add_parser('select')
    comparison = sub.add_parser('compare')
    comparison.add_argument('--store', type=Path, required=True)
    comparison.add_argument('--from-snapshot-id', required=True)
    comparison.add_argument('--to-snapshot-id', required=True)
    for command in (builder, reader, selector):
        command.add_argument('--store', type=Path, required=True)
        command.add_argument('--snapshot-id', required=command is builder)
    for command in (reader, selector):
        command.add_argument('--season')
        command.add_argument('--sequence')
        command.add_argument('--selection', type=Path)
    args = parser.parse_args(argv)
    try:
        if args.command == 'compare':
            print(json.dumps(compare(args), ensure_ascii=False, allow_nan=False))
            return 0
        require(args.snapshot_id is None or valid_snapshot_id(args.snapshot_id), 'invalid snapshot_id')
        result = build(args) if args.command == 'sqlite-build' else select(args) if args.command == 'select' else query(args)
        print(json.dumps(result, ensure_ascii=False, allow_nan=False))
        return 0
    except (OSError, ValueError, KeyError, TypeError, AttributeError, sqlite3.Error, RecursionError, OverflowError) as error:
        result = {'status': 'error', 'code': getattr(error, 'code', 'build_rejected' if
                  args.command == 'sqlite-build' else 'comparison_rejected' if args.command == 'compare'
                  else 'sql_rejected'), 'message': str(error)}
        if result['code'] in ('snapshot_missing', 'snapshot_invalid', 'interface_unsupported',
                              'knowledge_unavailable', 'pinned_unavailable'):
            result.update(availability='unavailable', requested_snapshot_id=args.snapshot_id,
                          actual_snapshot_id=None)
        print(json.dumps(result, ensure_ascii=False))
        return 1
