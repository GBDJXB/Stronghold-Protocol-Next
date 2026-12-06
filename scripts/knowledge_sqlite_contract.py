"""Public SQL interfaces and identities, independent from publication-provided digests."""


# A digest describes business records, not which SQL relations an interface promises.
# Keep even empty relations mandatory: partial coverage changes rows, not the interface.
PUBLIC_SCHEMAS = {1: {
    'snapshot_metadata': ('snapshot_id', 'season', 'sequence', 'client_build', 'content_version',
                          'sql_interface_version', 'bundle_format_version'),
    'coverage': ('scope', 'covenants_complete', 'operators_complete', 'forms_complete',
                 'members_complete', 'traits_complete', 'resources_complete'),
    'sources': ('source_id', 'kind', 'url', 'acquired_at', 'acquired_date', 'acquisition_note',
                'sha256', 'revision', 'attribution', 'evidence_path'),
    'source_limitations': ('source_id', 'limitation_index', 'limitation'),
    'covenants': ('covenant_id', 'name', 'activation_count', 'effect_source_text', 'source_description'),
    'covenant_conditions': ('covenant_id', 'activation_condition', 'activation_template'),
    'covenant_condition_parameters': ('covenant_id', 'parameter_index', 'source_value'),
    'covenant_sources': ('covenant_id', 'source_id', 'locator', 'role'),
    'operators': ('operator_id', 'name', 'source_namespace', 'source_scope',
                  'source_character_id', 'source_template_id'),
    'operator_form_records': ('form_id', 'operator_id', 'form_state', 'source_namespace',
                              'source_scope', 'description'),
    'operator_forms': ('form_id', 'operator_id', 'form_state', 'source_namespace',
                       'source_scope', 'description', 'name'),
    'form_memberships': ('form_id', 'covenant_id'),
    'traits': ('trait_id', 'description', 'garrison_description', 'event_type', 'effect_type',
               'source_namespace', 'source_scope'),
    'form_traits': ('form_id', 'trait_id', 'trait_index'),
    'trait_parameters': ('trait_id', 'parameter_index', 'parameter_key', 'source_value',
                         'source_value_text', 'semantic_status', 'unit'),
    'form_covenant_gains': ('form_id', 'trait_id', 'target_rule', 'condition_source_text', 'mapping_status'),
    'gain_targets': ('form_id', 'trait_id', 'covenant_id'),
    'operator_sources': ('operator_id', 'source_id', 'locator', 'role'),
    'form_sources': ('form_id', 'source_id', 'locator', 'role'),
    'trait_sources': ('trait_id', 'source_id', 'locator', 'role'),
    'operator_wiki_traits': ('operator_id', 'segment_index', 'type_source_text', 'source_text',
                            'source_id', 'locator'),
    'covenant_applicability': ('covenant_id', 'membership_mode', 'eligible_form_state',
                              'rule_source_text', 'source_id', 'locator'),
    'covenant_effect_clauses': ('covenant_id', 'clause_index', 'source_text', 'source_id', 'locator'),
    'effect_parameters': ('covenant_id', 'clause_index', 'parameter_index', 'attribute',
                          'numeric_value', 'expression', 'unit', 'condition_source_text', 'semantic_status'),
    'trait_confirmed_parameters': ('trait_id', 'parameter_key', 'numeric_value', 'unit',
                                   'condition_source_text', 'semantic_status'),
    'resources': ('resource_id', 'resource_kind', 'covenant_id', 'operator_id', 'resource_namespace',
                  'resource_source_id', 'url', 'srcset', 'source_id', 'locator', 'mapping_basis'),
}}
PUBLIC_VIEWS = {1: {'operator_forms'}}


def validate_public_schema(connection, version):
    """Check the version's relation kinds and columns without trusting manifest table lists."""
    if type(version) is not int or version not in PUBLIC_SCHEMAS:
        raise ValueError('unsupported public SQL schema version')
    relations = dict(connection.execute("SELECT name,type FROM sqlite_master WHERE type IN ('table','view')"))
    for name, columns in PUBLIC_SCHEMAS[version].items():
        expected_type = 'view' if name in PUBLIC_VIEWS[version] else 'table'
        if relations.get(name) != expected_type:
            raise ValueError(f'missing or inconsistent public {expected_type}: {name}')
        # Identifiers come only from this versioned code contract, not source material.
        cursor = connection.execute(f'SELECT * FROM "{name}" LIMIT 0')
        if tuple(column[0] for column in cursor.description) != columns:
            raise ValueError(f'missing or inconsistent public columns: {name}')


IDENTITY_FIELDS = {'source_namespace', 'source_scope', 'source_character_id', 'source_template_id',
                   'operator_id', 'form_id', 'form_state', 'covenant_id', 'trait_id',
                   'resource_id', 'resource_namespace', 'resource_source_id'}
ENTITY_TABLES = {'covenant': ('covenants', 'covenant_id'), 'operator': ('operators', 'operator_id'),
                 'form': ('operator_form_records', 'form_id')}
REFERENCE_TABLES = {'covenant_id': 'covenants', 'operator_id': 'operators', 'form_id': 'operator_form_records',
                    'trait_id': 'traits', 'resource_id': 'resources'}


def identity_namespace(table, row):
    return row.get('source_namespace') or row.get('resource_namespace') or (
        'prts.activity_table.bondInfoDict' if table == 'covenants' else 'public.' + table)


def identity_scope(row, applicability):
    return row.get('source_scope') or applicability_scope(applicability)


def applicability_scope(applicability):
    return f"{applicability['season']}/{applicability['sequence']}"
