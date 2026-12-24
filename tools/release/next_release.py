"""Decides whether this commit is a new release, and writes its notes.

    python tools/release/next_release.py <notes file>

The version is the one in POEFIXER_PLUGIN_INFO. It is a new release when the repository has no
v<version> tag yet; the notes are that version's section of CHANGELOG.md. Prints tag=v<version>
for a new release and nothing otherwise, in the form GITHUB_OUTPUT takes. Fails when a new
version has no section, so that no release goes out without notes.
"""
import re
import subprocess
import sys
from pathlib import Path

PLUGIN = Path(__file__).resolve().parents[2] / 'Plugins' / 'AntiGatekeep'


def plugin_version(source):
    match = re.search(r'POEFIXER_PLUGIN_INFO\(\s*"[^"]*",\s*"[^"]*",\s*"(\d+\.\d+\.\d+)"', source)
    if not match:
        sys.exit('no version found in POEFIXER_PLUGIN_INFO')
    return match.group(1)


def section(changelog, version):
    match = re.search(r'^## %s[ \t]*\n(.*?)(?=^## |\Z)' % re.escape(version), changelog, re.S | re.M)
    return match.group(1).strip() if match else ''


def main():
    version = plugin_version((PLUGIN / 'src' / 'ZonePathRadar.cpp').read_text(encoding='utf-8'))
    tag = 'v' + version
    found = subprocess.run(['git', 'ls-remote', '--tags', 'origin', 'refs/tags/' + tag],
                           check=True, capture_output=True, text=True).stdout.strip()
    if found:
        print(tag + ' is already released', file=sys.stderr)
        return
    notes = section((PLUGIN / 'CHANGELOG.md').read_text(encoding='utf-8'), version)
    if not notes:
        sys.exit('CHANGELOG.md has no section "## %s"' % version)
    Path(sys.argv[1]).write_text(notes + '\n', encoding='utf-8')
    sys.stdout.reconfigure(newline='\n')   # no CR in GITHUB_OUTPUT on Windows
    print('tag=' + tag)


if __name__ == '__main__':
    main()
