"""Offline knowledge checks with before/after source fingerprints."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def fingerprint(root):
    paths = list((root / 'scripts').glob('*.py'))
    paths += list((root / 'scripts').glob('*.ps1'))
    paths += list((root / 'scripts').glob('*requirements.txt'))
    paths += list((root / '.github' / 'workflows').glob('*.yml'))
    paths += [p for p in (root / 'scripts' / 'fixtures' / 'knowledge-fixed').rglob('*')
              if p.is_file()]
    return {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sorted(paths)}


def static_checks(root, sources):
    for name in sources:
        path = root / name
        # Archived fixture bytes are fingerprinted, not reformatted as source code.
        if name.startswith('scripts/fixtures/'):
            continue
        text = path.read_text(encoding='utf-8-sig')
        if path.suffix == '.py':
            compile(text, str(path), 'exec')
        for number, line in enumerate(text.splitlines(), 1):
            if line.rstrip(' \t') != line:
                raise ValueError(f'{name}:{number}: trailing whitespace')
        if text and not text.endswith('\n'):
            raise ValueError(f'{name}: missing final newline')


def write_report(path, report):
    """Replace a complete report atomically; interrupted checks retain a false report."""
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(mode='w', encoding='utf-8', dir=path.parent,
                                         prefix=path.name+'.', suffix='.tmp', delete=False) as stream:
            temporary = Path(stream.name)
            stream.write(json.dumps(report, indent=2) + '\n')
        os.replace(temporary, path)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--static-only', action='store_true')
    parser.add_argument('--report', type=Path, default=ROOT / 'build/knowledge-checks.json')
    args = parser.parse_args()
    report = {'before': None, 'after': None, 'checks_passed': False,
              'source_unchanged': False, 'accepted': False, 'static_only': args.static_only}
    # Invalidate a prior success before any source scan or subprocess can fail.
    try:
        write_report(args.report, report)
    except OSError as error:
        print(f'Cannot initialize current check report: {error}', file=sys.stderr)
        return 1
    try:
        report['before'] = fingerprint(ROOT)
        static_checks(ROOT, report['before'])
        if not args.static_only:
            result = subprocess.run([sys.executable, '-B', '-X', 'utf8', '-m', 'unittest',
                                     'discover', '-s', 'scripts', '-p', 'test_knowledge*.py', '-v'],
                                    cwd=ROOT, check=False)
            if result.returncode:
                raise RuntimeError(f'Knowledge tests exited {result.returncode}')
        report['checks_passed'] = True
    except Exception as error:
        report['error'] = str(error)
        print(str(error), file=sys.stderr)
    finally:
        try:
            report['after'] = fingerprint(ROOT)
        except Exception as error:
            message = f'Final source scan failed: {error}'
            report['error'] = report.get('error', '') + ('; ' if report.get('error') else '') + message
            print(message, file=sys.stderr)
        report['source_unchanged'] = (report['before'] is not None and
                                      report['after'] is not None and
                                      report['before'] == report['after'])
        report['accepted'] = report['checks_passed'] and report['source_unchanged']
        try:
            write_report(args.report, report)
        except OSError as error:
            print(f'Cannot finish current check report: {error}', file=sys.stderr)
            return 1
    if not report['source_unchanged']:
        print('Source files changed during checks; rerun after edits stop.', file=sys.stderr)
    print(f'Knowledge check report: {args.report}')
    return 0 if report['accepted'] else 1


if __name__ == '__main__':
    sys.exit(main())
