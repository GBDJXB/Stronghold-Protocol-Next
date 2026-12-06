"""Discover publications from a bounded prefix of their authoritative manifests."""
import codecs
import json


PREFIX_BYTES = 64 * 1024
DISCOVERY_FIELDS = {'format_version', 'metadata', 'publication_order'}


def read_discovery(directory, read_json):
    """Skip large trailing record summaries; unusual layouts use the full JSON reader."""
    path = directory / 'manifest.json'
    try:
        with path.open('rb') as stream:
            raw = stream.read(PREFIX_BYTES)
        # A byte limit can split the final UTF-8 character. Incomplete trailing
        # bytes cannot affect fully decoded metadata before that point.
        text = codecs.getincrementaldecoder('utf-8')().decode(raw, final=False)
        decoder = json.JSONDecoder()
        position = len(text) - len(text.lstrip())
        if text[position:position + 1] != '{':
            raise ValueError('manifest must be an object')
        position += 1
        fields, previous = {}, ''
        while True:
            position += len(text[position:]) - len(text[position:].lstrip())
            key, position = decoder.raw_decode(text, position)
            if type(key) is not str or key <= previous:
                raise ValueError('noncanonical manifest key order')
            previous = key
            position += len(text[position:]) - len(text[position:].lstrip())
            if text[position:position + 1] != ':':
                raise ValueError('missing field separator')
            position += 1
            position += len(text[position:]) - len(text[position:].lstrip())
            value, position = decoder.raw_decode(text, position)
            position += len(text[position:]) - len(text[position:].lstrip())
            separator = text[position:position + 1]
            # In particular, never accept a number truncated at the byte limit.
            if separator not in (',', '}'):
                raise ValueError('incomplete manifest field')
            if key in DISCOVERY_FIELDS:
                fields[key] = value
            if fields.keys() >= DISCOVERY_FIELDS:
                return fields
            if separator == '}':
                raise ValueError('missing discovery metadata')
            position += 1
    except (OSError, ValueError, KeyError, TypeError, IndexError, RecursionError):
        try:
            return read_json(path)
        except RecursionError as error:
            # Discovery callers already skip ValueError candidates. A malformed
            # nesting depth must not make every other publication unavailable.
            raise ValueError('manifest nesting exceeds supported depth') from error
