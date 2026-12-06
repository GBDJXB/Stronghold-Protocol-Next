"""Filter saved read_thread JSON; read stdin or --input, never contact the app.

Default output contains messages, status and the original paging cursor only.
Use --item ID to explicitly inspect one command/tool item. All output is bounded
valid JSON; truncated=true means local omissions, independently of page.hasMore.
"""
import argparse
import json
from pathlib import Path
import sys


INPUT_LIMIT = 8 * 1024 * 1024


def payload(value):
    if not isinstance(value, dict):
        raise ValueError('Expected a read_thread JSON object')
    if 'turns' not in value:
        candidates = []
        content = value.get('content', [])
        if not isinstance(content, list):
            raise ValueError('MCP content must be an array')
        for block in content:
            if isinstance(block, dict) and block.get('type') == 'text':
                try:
                    candidate = json.loads(block.get('text', ''))
                except (ValueError, TypeError):
                    continue
                if isinstance(candidate, dict) and 'turns' in candidate:
                    candidates.append(candidate)
        if len(candidates) != 1:
            raise ValueError('Expected exactly one read_thread payload in MCP content')
        value = candidates[0]
    if not isinstance(value.get('turns'), list):
        raise ValueError('turns must be an array')
    page = value.get('page')
    if not isinstance(page, dict) or type(page.get('hasMore')) is not bool:
        raise ValueError('page.hasMore must be a boolean')
    if page.get('nextCursor') is not None and not isinstance(page['nextCursor'], str):
        raise ValueError('page.nextCursor must be a string or null')
    for turn in value['turns']:
        if not isinstance(turn, dict) or not isinstance(turn.get('items'), list):
            raise ValueError('Each turn must contain an items array')
        if any(not isinstance(item, dict) for item in turn['items']):
            raise ValueError('Each item must be an object')
    return value


def label(value):
    if isinstance(value, str) and len(value) > 256:
        raise ValueError('Metadata text exceeds 256 characters')
    return value if isinstance(value, str) else None


def encoded(value):
    return json.dumps(value, ensure_ascii=False, separators=(',', ':'))


def summarize(value, max_messages=20, message_chars=2000, output_chars=16000, item_id=None):
    value = payload(value)
    thread = value.get('thread', {})
    if not isinstance(thread, dict):
        raise ValueError('thread must be an object')
    result = {'threadId': label(thread.get('id')), 'status': label(thread.get('status')),
              'page': {'hasMore': value['page']['hasMore'],
                       'nextCursor': value['page'].get('nextCursor')},
              'messages': [], 'omittedMessages': 0, 'truncated': False}
    found = []
    for turn in value['turns']:
        for item in turn['items']:
            if item_id is not None:
                if item.get('id') == item_id:
                    found.append(item)
                continue
            kind = item.get('type')
            if kind not in ('userMessage', 'agentMessage'):
                continue
            if kind == 'agentMessage':
                text = item.get('text', '')
                if not isinstance(text, str):
                    raise ValueError('Agent message text must be a string')
            else:
                content = item.get('content', [])
                if not isinstance(content, list):
                    raise ValueError('User message content must be an array')
                parts = [block.get('text', '') for block in content
                         if isinstance(block, dict) and block.get('type') == 'text']
                if any(not isinstance(part, str) for part in parts):
                    raise ValueError('User text blocks must contain strings')
                text = '\n'.join(parts)
            if len(result['messages']) >= max_messages:
                result['omittedMessages'] += 1
                continue
            result['messages'].append({'turnId': label(turn.get('id')),
                                       'status': label(turn.get('status')),
                                       'id': label(item.get('id')), 'type': kind,
                                       'text': text[:message_chars],
                                       'truncated': len(text) > message_chars})
    if item_id is not None:
        if len(found) != 1:
            raise ValueError('Requested item must exist exactly once')
        detail = encoded(found[0])
        result['item'] = {'id': label(item_id), 'type': label(found[0].get('type')),
                          'detail': detail[:message_chars],
                          'truncated': len(detail) > message_chars}
    result['truncated'] = (result['omittedMessages'] > 0 or
                           any(message['truncated'] for message in result['messages']) or
                           result.get('item', {}).get('truncated', False))
    # Bound the serialized JSON, including escaping and metadata. Preserve the
    # cursor exactly; refuse metadata that cannot fit instead of corrupting it.
    while len(encoded(result)) + 1 > output_chars:
        entries = result['messages'] + ([result['item']] if 'item' in result else [])
        entry = max(entries, key=lambda row: len(row.get('text', row.get('detail', ''))),
                    default=None)
        if entry is not None:
            key = 'text' if 'text' in entry else 'detail'
            if entry[key]:
                excess = len(encoded(result)) + 1 - output_chars
                entry[key] = entry[key][:-max(1, excess)]
                entry['truncated'] = result['truncated'] = True
                continue
        if result['messages']:
            result['messages'].pop()
            result['omittedMessages'] += 1
            result['truncated'] = True
        else:
            raise ValueError('Output budget cannot preserve metadata and cursor')
    return result


def bounded_integer(low, high):
    def parse(value):
        number = int(value)
        if not low <= number <= high:
            raise argparse.ArgumentTypeError(f'Expected {low}..{high}')
        return number
    return parse


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input', type=Path, help='Saved JSON file; default: UTF-8 stdin')
    parser.add_argument('--max-messages', type=bounded_integer(1, 200), default=20)
    parser.add_argument('--message-chars', type=bounded_integer(1, 100000), default=2000)
    parser.add_argument('--output-chars', type=bounded_integer(512, 1000000), default=16000)
    parser.add_argument('--item', help='Explicitly expand exactly one item by ID')
    args = parser.parse_args()
    try:
        if args.input:
            with args.input.open('rb') as stream:
                raw = stream.read(INPUT_LIMIT + 1)
        else:
            raw = sys.stdin.buffer.read(INPUT_LIMIT + 1)
        if len(raw) > INPUT_LIMIT:
            raise ValueError('Input exceeds 8 MiB limit; request a smaller page')
        value = json.loads(raw.decode('utf-8-sig'))
        result = summarize(value, args.max_messages, args.message_chars,
                           args.output_chars, args.item)
        print(encoded(result))
        return 0
    except (ValueError, OSError, RecursionError):
        print(encoded({'error': 'Invalid input, missing/duplicate item, or insufficient output budget'}))
        return 2


if __name__ == '__main__':
    sys.exit(main())
