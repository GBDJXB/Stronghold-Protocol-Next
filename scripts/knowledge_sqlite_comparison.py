"""Read independently retained manifests; summaries never reconstruct deleted text."""
import json
import re

from knowledge import read_json, require
from knowledge_snapshot_ids import valid_snapshot_id
from knowledge_sqlite_contract import (ENTITY_TABLES, IDENTITY_FIELDS, REFERENCE_TABLES,
                                       PUBLIC_SCHEMAS, applicability_scope, identity_namespace)
from knowledge_sqlite_content import SQL_INTERFACE_VERSION


LIMITATIONS = [
    'Evidence is retained business-record digests, not reconstructed old text or a signature.',
    'same means equal recorded rules and relationship closure, not strategy correctness or current-client applicability.',
    'added/missing refer to these declared snapshots, not presence/absence from the game.',
    'No arbitrary SQL/script dependency recovery, cross-season identity mapping or automatic script repair.',
    'Provenance-only publication changes are excluded from business-record digests; consult snapshot sources separately.',
]


# The retained manifest is evidence, not authority for its own coverage. These
# keys and the versioned SQL columns define the complete v2/v3 digest contract.
DIGEST_PRIMARY_KEYS = {
    'covenants': ['covenant_id'],
    'covenant_conditions': ['covenant_id'],
    'covenant_condition_parameters': ['covenant_id', 'parameter_index'],
    'operators': ['operator_id'],
    'operator_form_records': ['form_id'],
    'form_memberships': ['form_id', 'covenant_id'],
    'traits': ['trait_id'],
    'form_traits': ['form_id', 'trait_id'],
    'trait_parameters': ['trait_id', 'parameter_index'],
    'form_covenant_gains': ['form_id', 'trait_id'],
    'gain_targets': ['form_id', 'trait_id', 'covenant_id'],
    'operator_wiki_traits': ['operator_id', 'segment_index'],
    'covenant_applicability': ['covenant_id'],
    'covenant_effect_clauses': ['covenant_id', 'clause_index'],
    'effect_parameters': ['covenant_id', 'clause_index', 'parameter_index'],
    'trait_confirmed_parameters': ['trait_id', 'parameter_key'],
    'resources': ['resource_id'],
}


def retained_manifest(store, identity):
    try:
        manifest = read_json(store / identity / 'manifest.json')
        metadata = manifest['metadata']
        require(type(manifest['format_version']) is int and manifest['format_version'] == 1,
                'unsupported manifest format')
        require(metadata['snapshot_id'] == identity and metadata['content_version'] == identity,
                'inconsistent snapshot identity')
        require(all(type(metadata[key]) is str and metadata[key].strip() for key in ('season', 'sequence')),
                'missing snapshot context')
        require(type(metadata['sql_interface_version']) is int, 'missing SQL interface version')
        json.dumps(manifest, allow_nan=False)
        return manifest, None
    except (OSError, ValueError, KeyError, TypeError, AttributeError, RecursionError) as error:
        return None, str(error)


def validate_identity(proof, table, summary, ancestors=()):
    require(table not in ancestors, 'cyclic identity proof')
    require(type(proof) is dict and type(proof.get('record')) is dict, 'missing identity record')
    record = proof['record']
    fields = IDENTITY_FIELDS & set(summary['tables'][table])
    require(set(record) == fields | {'table', 'namespace', 'scope'} and record['table'] == table,
            'invalid identity fields/table')
    for key, value in record.items():
        nullable = key == 'source_template_id' or table == 'resources' and key in ('operator_id', 'covenant_id')
        require(nullable and value is None or type(value) is str and bool(value.strip()),
                'missing identity namespace/scope/identifier')
    scope = applicability_scope(summary['applicability'])
    require(record['scope'] == scope and record.get('source_scope', scope) == scope, 'invalid identity scope')
    namespace = identity_namespace(table, record)
    require(record['namespace'] == namespace, 'inconsistent identity namespace')
    if 'form_state' in record:
        require(record['form_state'] in ('ordinary', 'elite'), 'invalid form identity state')
    refs = {key: target for key, target in REFERENCE_TABLES.items()
            if key in record and record[key] is not None and target != table}
    require(set(proof) == {'record'} | set(refs), 'missing identity owner/reference')
    for key, target in refs.items():
        validate_identity(proof[key], target, summary, (*ancestors, table))
        require(proof[key]['record'][key] == record[key], 'inconsistent identity reference')
        target_kind = next((kind for kind, (name, _) in ENTITY_TABLES.items() if name == target), None)
        canonical = summary['identities']['entities'][target_kind][record[key]] if target_kind else (
            summary['identities']['relations'][target][json.dumps([record[key]], ensure_ascii=False, separators=(',', ':'))])
        require(proof[key] == canonical, 'inconsistent linked identity proof')


def validate_summary(summary, metadata):
    require(type(summary) is dict and summary['schema'] in (
            'public-relational-records-v2', 'public-relational-records-v3',
            'public-relational-records-v4', 'public-relational-records-v5'),
            'incomparable digest schema')
    require(summary['applicability'] == {key: metadata[key] for key in ('season', 'sequence')},
            'inconsistent digest context')
    tables = summary['tables']
    version = metadata['sql_interface_version']
    require(type(version) is int and version in PUBLIC_SCHEMAS, 'unsupported digest interface')
    expected_tables = {name: list(PUBLIC_SCHEMAS[version][name]) for name in DIGEST_PRIMARY_KEYS}
    require(tables == expected_tables, 'incomplete or inconsistent digest table contract')
    for name, columns in tables.items():
        require(re.fullmatch('[a-z_]+', name) and type(columns) is list and columns and
                all(type(column) is str and column for column in columns) and len(set(columns)) == len(columns),
                'invalid table/column contract')
    keys = summary['primary_keys']
    require(keys == DIGEST_PRIMARY_KEYS, 'incomplete or inconsistent primary-key contract')
    # JSON spelling is not identity. Normalize both the digest and proof maps
    # before any references or diffs, rejecting colliding aliases explicitly.
    for group in (summary['relations'], summary['identities']['relations']):
        require(set(group) == set(tables), 'invalid relation groups')
        for name, records in group.items():
            require(type(records) is dict, 'invalid relation map')
            normalized = {}
            for key, value in records.items():
                parts = json.loads(key)
                require(type(parts) is list and len(parts) == len(keys[name]), 'invalid relation key')
                require(all((type(part) is int and part >= 0) if column.endswith('_index')
                            else (type(part) is str and bool(part))
                            for column, part in zip(keys[name], parts)), 'invalid relation key type')
                canonical = json.dumps(parts, ensure_ascii=False, separators=(',', ':'))
                require(canonical not in normalized, 'duplicate canonical relation identity')
                normalized[canonical] = value
            group[name] = normalized
    for kind, (table, _) in ENTITY_TABLES.items():
        related = {json.loads(key)[0] for key in summary['relations'][table]}
        require(related == set(summary['entities'][kind]), 'entity/relation inventory differs')
    for table, kind in (('covenant_conditions', 'covenant'),
                        ('covenant_applicability', 'covenant'),
                        ('covenant_effect_clauses', 'covenant'),
                        ('form_traits', 'form'),
                        ('operator_wiki_traits', 'operator')):
        owners = {json.loads(key)[0] for key in summary['relations'][table]}
        require(owners == set(summary['entities'][kind]),
                f'missing mandatory {table} records')
    clause_ids = {tuple(json.loads(key)[:2])
                  for key in summary['relations']['covenant_effect_clauses']}
    require(all(tuple(json.loads(key)[:2]) in clause_ids
                for key in summary['relations']['effect_parameters']),
            'effect parameter references a missing covenant clause')
    for name, columns in keys.items():
        require(type(columns) is list and columns and all(type(column) is str and column in tables[name] for column in columns)
                and len(set(columns)) == len(columns), 'invalid primary-key contract')
    for group, expected in [('entities', set(ENTITY_TABLES)), ('relations', set(tables))]:
        require(type(summary[group]) is dict and set(summary[group]) == expected, 'invalid record groups')
        identities = summary['identities'][group]
        require(type(identities) is dict and set(identities) == expected, 'missing identity groups')
        for name, records in summary[group].items():
            record_ids = identities[name]
            require(type(records) is dict and type(record_ids) is dict and set(records) == set(record_ids),
                    'missing record identities')
            table = ENTITY_TABLES[name][0] if group == 'entities' else name
            for key, value in records.items():
                require(type(key) is str and key and type(value) is str and re.fullmatch('[a-f0-9]{64}', value),
                        'invalid record digest')
                validate_identity(record_ids[key], table, summary)
                record = record_ids[key]['record']
                if group == 'entities':
                    require(record[ENTITY_TABLES[name][1]] == key, 'inconsistent entity identity')
                else:
                    values = json.loads(key)
                    require(type(values) is list and len(values) == len(keys[name]) and
                            all(type(v) is int and v >= 0 or type(v) is str and v for v in values),
                            'invalid relation identity key')
                    require(all(record[column] == value for column, value in zip(keys[name], values) if column in record),
                            'inconsistent relation identity key')
    form_records = summary['identities']['relations']['operator_form_records']
    require({proof['record']['operator_id'] for proof in form_records.values()}
            == set(summary['entities']['operator']), 'missing mandatory operator_form_records records')


def compare_records(store, older, newer):
    for identity in (older, newer):
        require(valid_snapshot_id(identity),
                'invalid comparison snapshot_id')
    old, old_error = retained_manifest(store, older)
    new, new_error = retained_manifest(store, newer)
    result = {'status': 'ok', 'from_snapshot_id': older, 'to_snapshot_id': newer,
              'comparison_status': 'unknown', 'entities': {}, 'relations': {},
              'snapshots': {side: {key: manifest.get(key) for key in
                  ('metadata', 'coverage', 'sources', 'database_sha256')} if manifest else None
                  for side, manifest in [('from', old), ('to', new)]}, 'limitations': LIMITATIONS,
              'unknown_reasons': []}
    if old_error or new_error:
        result['unknown_reasons'] = [f'{side}: {message}' for side, message in
                                     [('from', old_error), ('to', new_error)] if message]
        return result
    try:
        a, b = old['record_digests'], new['record_digests']
        validate_summary(a, old['metadata'])
        validate_summary(b, new['metadata'])
        require(a['schema'] == b['schema'], 'incomparable digest semantics')
        require(old['metadata']['sql_interface_version'] == SQL_INTERFACE_VERSION, 'unsupported comparison interface')
        require(a['applicability'] == b['applicability'] == {
            key: old['metadata'][key] for key in ('season', 'sequence')}, 'incomparable context')
        require(all(old['metadata'][key] == new['metadata'][key] for key in
                    ('season', 'sequence', 'sql_interface_version')), 'incomparable snapshot context/interface')
        require(a['tables'] == b['tables'] and a['primary_keys'] == b['primary_keys'], 'incomparable table/column/key contract')
        for group in ('entities', 'relations'):
            require(type(a[group]) is dict and type(b[group]) is dict and set(a[group]) == set(b[group]),
                    'incomparable record groups')
            for name in a[group]:
                left, right = a[group][name], b[group][name]
                require(type(left) is dict and type(right) is dict, 'invalid record map')
                for records in (left, right):
                    require(all(type(key) is str and type(value) is str and
                                re.fullmatch('[a-f0-9]{64}', value) for key, value in records.items()),
                            'invalid record digest')
                left_ids, right_ids = a['identities'][group][name], b['identities'][group][name]
                require(type(left_ids) is dict and type(right_ids) is dict and
                        set(left_ids) == set(left) and set(right_ids) == set(right), 'missing record identities')
                for record_ids in (left_ids, right_ids):
                    require(all(type(value) is dict and value for value in record_ids.values()),
                            'invalid record identity')
                result[group][name] = {}
                for key in sorted(left.keys() | right.keys()):
                    if key in left and key in right and left_ids[key] != right_ids[key]:
                        state = 'unknown'
                        result['unknown_reasons'].append(f'{group}.{name}.{key}: incomparable identity')
                    else:
                        state = 'added' if key not in left else 'missing' if key not in right else (
                            'same' if left[key] == right[key] else 'changed')
                    result[group][name][key] = state
        result['comparison_status'] = 'partially_comparable' if result['unknown_reasons'] else 'comparable'
    except (ValueError, KeyError, TypeError, AttributeError, RecursionError) as error:
        result.update(entities={}, relations={}, unknown_reasons=[str(error)])
    return result


def compare(args):
    return compare_records(args.store, args.from_snapshot_id, args.to_snapshot_id)
