"""Context-scoped discovery and reusable immutable knowledge references."""
from contextlib import ExitStack, contextmanager, closing
import sqlite3
from collections import deque

from knowledge import read_json, require
from knowledge_snapshot_ids import valid_snapshot_id
from knowledge_sqlite import (KnowledgeError, SQL_INTERFACE_VERSION, load_valid_snapshot,
                              publication_receipt_required, MAX_PUBLICATION_ORDER)
from knowledge_sqlite_discovery import read_discovery


def reference(opened):
    metadata = opened['metadata']
    return {'format_version': 1, 'snapshot_id': metadata['snapshot_id'],
            'database_sha256': opened['manifest']['database_sha256'],
            **{key: metadata[key] for key in ('season', 'sequence', 'sql_interface_version')}}


def selection_result(opened, requested, reason):
    return {'status': 'ok', 'snapshot_id': opened['metadata']['snapshot_id'],
            'requested_snapshot_id': requested, 'actual_snapshot_id': opened['metadata']['snapshot_id'],
            'selection_reason': reason, 'selection': reference(opened),
            'metadata': opened['metadata'], 'coverage': opened['coverage'],
            'sources': opened['sources'], 'evidence_available': opened['evidence_available'],
            'warnings': opened['warnings']}


def legacy_order_ceiling(store):
    """Legacy DBs have no bound order receipt; require the retained catalog for ranking."""
    try:
        with closing(sqlite3.connect((store/'.publication.sqlite3').resolve().as_uri()+'?mode=ro',
                                     uri=True)) as db:
            row = db.execute('SELECT value FROM publication_sequence WHERE singleton=1').fetchone()
        return row[0] if row and type(row[0]) is int and 0 <= row[0] < MAX_PUBLICATION_ORDER else None
    except (OSError, sqlite3.Error):
        return None


def publications(store, season, sequence, use_prefix=True):
    candidates = []
    for path in store.iterdir() if store.is_dir() else []:
        if not path.is_dir() or not valid_snapshot_id(path.name):
            continue
        try:
            manifest = (read_discovery(path, read_json) if use_prefix
                        else read_json(path / 'manifest.json'))
            metadata = manifest['metadata']
            order = manifest['publication_order']
            if (type(manifest['format_version']) is not int or manifest['format_version'] != 1 or
                    metadata['snapshot_id'] != path.name or metadata['content_version'] != path.name):
                continue
            if (metadata['season'], metadata['sequence'], metadata['sql_interface_version']) != (
                    season, sequence, SQL_INTERFACE_VERSION):
                continue
            if type(order) is int and order > 0 and type(metadata['sql_interface_version']) is int:
                candidates.append((order, path.name))
        except (OSError, ValueError, KeyError, TypeError, AttributeError, RecursionError):
            continue
    return sorted(candidates, reverse=True)


def replacement_context(store, snapshot_id):
    manifest = read_json(store / snapshot_id / 'manifest.json')
    metadata = manifest['metadata']
    require(type(manifest['format_version']) is int and manifest['format_version'] == 1,
            'unsupported retained manifest')
    require(metadata['snapshot_id'] == snapshot_id and metadata['content_version'] == snapshot_id,
            'inconsistent retained identity')
    require(all(type(metadata[key]) is str and metadata[key].strip() for key in ('season', 'sequence')),
            'missing retained context')
    require(type(metadata['sql_interface_version']) is int and
            metadata['sql_interface_version'] == SQL_INTERFACE_VERSION, 'incompatible retained interface')
    order = manifest['publication_order']
    require(type(order) is int and order > 0, 'missing retained publication order')
    return metadata['season'], metadata['sequence'], order


@contextmanager
def open_selected_snapshot(store, snapshot_id=None, season=None, sequence=None, selection=None):
    require((season is None) == (sequence is None), 'season and sequence must be supplied together')
    if selection is not None:
        require(snapshot_id is None and season is None, 'selection cannot be combined with snapshot/context options')
        try:
            token = read_json(selection)
            token = token.get('selection', token)
            require(type(token['format_version']) is int and token['format_version'] == 1,
                    'unsupported selection format')
            identity = token['snapshot_id']
            require(valid_snapshot_id(identity),
                    'invalid pinned snapshot_id')
            stack = ExitStack()
            with stack:
                opened = stack.enter_context(load_valid_snapshot(store, identity))
                require(token == reference(opened), 'pinned hash or context no longer matches')
                stack = stack.pop_all()
        except (KnowledgeError, OSError, ValueError, KeyError, TypeError, AttributeError, RecursionError) as error:
            raise KnowledgeError('pinned_unavailable', str(error)) from error
        with stack:
            yield opened, selection_result(opened, identity, 'pinned')
        return
    original_error, threshold, requested = None, 0, snapshot_id
    if snapshot_id is not None:
        stack = ExitStack()
        try:
            with stack:
                opened = stack.enter_context(load_valid_snapshot(store, snapshot_id))
                stack = stack.pop_all()
        except KnowledgeError as error:
            original_error = error
        else:
            with stack:
                require(season is None or (season, sequence) == (
                    opened['metadata']['season'], opened['metadata']['sequence']), 'snapshot context mismatch')
                yield opened, selection_result(opened, snapshot_id, 'explicit')
            return
        try:
            old_season, old_sequence, threshold = replacement_context(store, snapshot_id)
        except (OSError, ValueError, KeyError, TypeError, RecursionError) as error:
            raise original_error from error
        require(season is None or (season, sequence) == (old_season, old_sequence), 'snapshot context mismatch')
        season, sequence = old_season, old_sequence
    require(season and sequence, 'default selection requires season and sequence')
    legacy_ceiling = legacy_order_ceiling(store)
    candidates = deque(publications(store, season, sequence))
    using_prefix = True
    while candidates:
        order, identity = candidates.popleft()
        if order <= threshold:
            continue
        stack = ExitStack()
        try:
            with stack:
                opened = stack.enter_context(load_valid_snapshot(store, identity))
                stack = stack.pop_all()
        except KnowledgeError:
            continue
        with stack:
            actual = opened['metadata']
            if (not publication_receipt_required(opened['manifest']) and
                    (legacy_ceiling is None or order > legacy_ceiling)):
                continue
            if (opened['manifest']['publication_order'] != order or
                    (actual['season'], actual['sequence'], actual['sql_interface_version']) !=
                    (season, sequence, SQL_INTERFACE_VERSION)):
                # Full validation remains authoritative if discovery and opening
                # disagree. Re-sort full manifests before trying a lower candidate.
                if using_prefix:
                    candidates = deque(publications(store, season, sequence, use_prefix=False))
                    using_prefix = False
                continue
            result = selection_result(opened, requested,
                'requested_snapshot_invalid' if requested else 'latest_compatible')
            if requested:
                from knowledge_sqlite_comparison import compare_records
                result['comparison'] = compare_records(store, requested, identity)
                result['warnings'] = [*result['warnings'], {'code': 'snapshot_replaced',
                    'reason': original_error.code, 'requested_snapshot_id': requested,
                    'actual_snapshot_id': identity,
                    'message': 'Using a newer compatible snapshot; rule content may differ. Script reuse remains the author\'s decision.'}]
            yield opened, result
        return
    if original_error:
        raise original_error
    raise KnowledgeError('knowledge_unavailable', 'No valid compatible published snapshot in this season/sequence')


def select(args):
    with open_selected_snapshot(args.store, args.snapshot_id, args.season, args.sequence,
                                args.selection) as (_, result):
        return result
