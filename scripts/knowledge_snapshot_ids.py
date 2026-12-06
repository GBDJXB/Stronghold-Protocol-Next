"""Portable directory identities for immutable SQLite knowledge publications."""
import re


def valid_snapshot_id(value):
    """Accept only names Windows can preserve as an ordinary directory component."""
    if type(value) is not str or re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.-]{0,99}', value) is None:
        return False
    if value.endswith('.'):
        return False
    # Windows reserves device basenames even when followed by an extension.
    basename = value.split('.', 1)[0].upper()
    return basename not in {'CON', 'PRN', 'AUX', 'NUL'} and re.fullmatch(r'(COM|LPT)[1-9]', basename) is None
