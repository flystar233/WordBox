# okjlpt 词表 → Edge TTS 的 Nanami 读音（16kHz 单声道 Opus 20kbps lowdelay 40ms 帧）
#
#   python tools/okjlpt_nanami.py              合成全部（按读音去重，805 词 → 787 个文件）
#   python tools/okjlpt_nanami.py --limit 20   只做前 20 个（试听）
#   python tools/okjlpt_nanami.py --rate -20%  改语速
#
# 输入：data/src/jlpt/okjlpt/n5.json
# 输出：data/audio/okjlpt_nanami/<键>.opus，键 = sha1("ja|" + 读音) 前 16 位
#       和 tts_edge.py / audiopack.js 的日语键算法完全一致（Nanami 按读音算，同音词共用一个文件）
#
# 为什么按读音而不是写法：Nanami 是端到端模型，喂汉字会自己查读音，可能和词库不一致
# （比如 日本 读 にほん 还是 にっぽん）。这里直接用 okjlpt 给的平假名，读音绝对可控。
#
# tidy() 复用 tts.py：去首尾静音 + RMS 均衡 -14dBFS + 软限幅 + 6ms 淡入淡出，和现有读音包同一套处理。
import argparse
import asyncio
import hashlib
import io
import json
import os
import subprocess
import sys
import time
from pathlib import Path

import edge_tts
import soundfile as sf

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tts import tidy, FFMPEG_DEFAULT   # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / 'data' / 'src' / 'jlpt' / 'okjlpt' / 'n5.json'
OUT = ROOT / 'data' / 'audio' / 'okjlpt_nanami'
VOICE = 'ja-JP-NanamiNeural'


def key_of(reading):
    return hashlib.sha1(('ja|' + reading).encode('utf-8')).hexdigest()[:16]


def load_jobs():
    """805 词按读音去重 → [(写法, 读音, 键)]，同一个读音只合成一次"""
    rows = json.load(open(SRC, encoding='utf-8'))
    seen = {}
    for r in rows:
        rd = r['reading']
        seen.setdefault(key_of(rd), (r['word'], rd))
    return [(w, rd, k) for k, (w, rd) in seen.items()]


async def synth(text, rate, dst, sem, ffmpeg, bitrate, application, frame_duration, tries=4):
    if dst.exists() and dst.stat().st_size > 200:
        return 'skip'
    async with sem:
        for attempt in range(tries):
            try:
                mp3 = b''
                async for chunk in edge_tts.Communicate(text, VOICE, rate=rate).stream():
                    if chunk['type'] == 'audio':
                        mp3 += chunk['data']
                if not mp3:
                    raise RuntimeError('空音频')
                wav = subprocess.run([ffmpeg, '-hide_banner', '-loglevel', 'error', '-f', 'mp3', '-i', 'pipe:0',
                                      '-ar', '24000', '-ac', '1', '-f', 'wav', 'pipe:1'],
                                     input=mp3, capture_output=True, check=True).stdout
                x, sr = sf.read(io.BytesIO(wav), dtype='float32')
                y = tidy(x, sr)
                if len(y) < 400:
                    raise RuntimeError(f'去静音后只剩 {len(y)} 采样')
                buf = io.BytesIO()
                sf.write(buf, y, 16000, subtype='PCM_16', format='WAV')
                tmp = dst.with_suffix('.tmp.opus')
                subprocess.run([ffmpeg, '-y', '-hide_banner', '-loglevel', 'error', '-f', 'wav', '-i', 'pipe:0',
                                '-c:a', 'libopus', '-b:a', bitrate, '-application', application,
                                '-frame_duration', str(frame_duration), '-ac', '1', str(tmp)],
                               input=buf.getvalue(), check=True)
                tmp.replace(dst)
                return 'ok'
            except Exception as e:
                if attempt == tries - 1:
                    print(f'  失败 {text}: {str(e)[:70]}')
                    return 'fail'
                await asyncio.sleep(2 + attempt * 2)


async def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--rate', default='-20%', help='语速，如 -10%% / -20%%（默认 -20%%，比 Nanami 的常规 -10%% 稍慢）')
    ap.add_argument('--limit', type=int, default=0)
    ap.add_argument('--concurrency', type=int, default=6)
    ap.add_argument('--bitrate', default='20k')
    ap.add_argument('--application', default='lowdelay')
    ap.add_argument('--frame-duration', default='40')
    ap.add_argument('--ffmpeg', default=FFMPEG_DEFAULT)
    a = ap.parse_args()

    jobs = load_jobs()
    if a.limit:
        jobs = jobs[:a.limit]
    OUT.mkdir(parents=True, exist_ok=True)
    print(f'Nanami {a.rate}：{len(jobs)} 个读音 → {OUT}')

    sem = asyncio.Semaphore(a.concurrency)
    t0 = time.time()
    results = await asyncio.gather(*(synth(rd, a.rate, OUT / f'{k}.opus', sem, a.ffmpeg,
                                           a.bitrate, a.application, a.frame_duration)
                                     for _, rd, k in jobs))
    from collections import Counter
    c = Counter(results)
    files = list(OUT.glob('*.opus'))
    total = sum(p.stat().st_size for p in files)
    print(f'完成 {c["ok"]}，跳过 {c["skip"]}，失败 {c["fail"]}；{time.time() - t0:.0f}s')
    print(f'{OUT}：{len(files)} 个，{total / 1048576:.2f} MB，平均 {total // max(len(files), 1)} 字节/词')
    if c['fail']:
        raise SystemExit(1)


if __name__ == '__main__':
    asyncio.run(main())
