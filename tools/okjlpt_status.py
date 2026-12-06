# 查看 okjlpt 抓取进度：python tools/okjlpt_status.py
#
# 读 data/src/jlpt/okjlpt/ 下的产物，报告每级的词数、例句覆盖率和最新进度行。
# 进度日志由 tools/okjlpt.py 实时追加，所以随时跑都能看到当前跑到哪了。
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DIR = ROOT / 'data' / 'src' / 'jlpt' / 'okjlpt'
LEVELS = ['n5', 'n4', 'n3', 'n2', 'n1']


def main():
    log = DIR / 'progress.log'
    print('=' * 62)
    print(f'{"级别":<6}{"词数":>6}{"例句":>12}{"真题":>10}{"教材":>10}   状态')
    print('-' * 62)
    for lv in LEVELS:
        j = DIR / f'{lv}.json'
        if not j.exists():
            print(f'{lv.upper():<6}{"-":>6}{"":>12}{"":>10}{"":>10}   未开始')
            continue
        try:
            rows = json.loads(j.read_text(encoding='utf-8'))
        except Exception:
            print(f'{lv.upper():<6}{"":>6}   （文件写入中）')
            continue
        n = len(rows)
        ex = sum(1 for r in rows if r.get('example'))
        exam = sum(1 for r in rows if r.get('exam'))
        bk = sum(1 for r in rows if r.get('books'))
        state = '完成' if ex == n and n else f'缺例句 {n - ex}'
        print(f'{lv.upper():<6}{n:>6}{ex:>7}/{n:<4}{exam:>10}{bk:>10}   {state}')
    print('=' * 62)

    if log.exists():
        lines = log.read_text(encoding='utf-8', errors='replace').strip().split('\n')
        print('最近进度：')
        for line in lines[-6:]:
            print('  ' + line)
    else:
        print('还没有进度日志（data/src/jlpt/okjlpt/progress.log）')


if __name__ == '__main__':
    sys.exit(main())
