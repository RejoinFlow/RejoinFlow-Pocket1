"""Generate either firmware locale with the same layout sources and strict checks."""
import argparse
import os
import subprocess
import sys
from pathlib import Path
from ui_messages import MESSAGES, tr
HERE = Path(__file__).resolve().parent
GENERATORS = ('home', 'offline', 'interaction', 'status-bar', 'feedback', 'connection', 'menu', 'panel', 'phone-ui', 'tools-ui', 'update-ui', 'ota-ui', 'reading-context')
parser = argparse.ArgumentParser()
parser.add_argument('--locale', choices=('zh-CN', 'en'), default='zh-CN')
parser.add_argument('--out', type=Path)
parser.add_argument('--check', action='store_true')
args = parser.parse_args()
if args.locale == 'en' and args.out is None:
    parser.error('English assets require --out; source-tree defaults stay Chinese')
for key in MESSAGES:
    tr(key)
env = {**os.environ, 'INK_UI_LOCALE': args.locale, 'PYTHONIOENCODING': 'utf-8'}
if args.out:
    env['INK_UI_OUTPUT'] = str(args.out.resolve())
for name in GENERATORS:
    subprocess.run([sys.executable, str(HERE / ('generate-' + name + '.py')), *(['--check'] if args.check else [])], env=env, check=True)
print(f'Device UI {args.locale}: all {len(GENERATORS)} generators verified')
