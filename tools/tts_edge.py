"""用 edge-tts（微软在线神经音色）给整本书合成读音。

用法：
  python tools/tts_edge.py --book ox3000 --voice en-US-AvaNeural --rate -10%
  python tools/tts_edge.py --book ox3000 --words huge,with     # 只做几个词
输出：data/audio/<短音色名>/<键>.opus（16kHz 单声道 Opus 12kbps 60ms 帧），
      键和 tts.py 一致，后面的 audiopack.js / audiodir.js 直接能用。

注意：音频由微软在线服务生成，随产品分发的授权不明确，仅自用稳妥。
"""
import argparse
import asyncio
import io
import os
import subprocess
import sys

import edge_tts
import numpy as np
import soundfile as sf

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tts import key_of, tidy  # 复用去静音/归一化/降采样  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FFMPEG = r'E:\Program Files\ImageMagick-7.1.1-Q16-HDRI\ffmpeg.exe'


def short_name(voice):
    # en-US-AvaNeural → ava
    v = voice.split('-')[-1]
    return v.replace('Neural', '').lower()


def words_of_book(tag, lang='en'):
    import json
    books = {}
    for d in ('books', 'books_ja'):
        p = os.path.join(ROOT, 'data', d, 'books.json')
        if os.path.exists(p):
            for b in json.load(open(p, encoding='utf-8')):
                books[b['tag']] = (d, b)
    d, b = books[tag]
    dict_ = json.load(open(os.path.join(ROOT, 'data', d, 'dict.json'), encoding='utf-8'))
    out = []
    for i in b['words']:
        e = dict_[i]
        w = e.get('w', '')
        if not w:
            continue
        # 全假名的词没有独立读音，就用词本身当读音（和 audiopack.js 的 readingOf(e) || e.w 一致）
        r = e.get('r', '') or (w if all('\u3040' <= c <= '\u30ff' for c in w) else '')
        out.append((w, r) if lang == 'ja' else w)
    return out


async def synth_one(text, voice, rate, out_dir, sem, done, total, lang='en', reading=''):
    key = key_of('ja', reading) if lang == 'ja' else key_of('en-us', text)   # 和 audiopack.js 的 readingOf(e) || e.w 对齐
    dst = os.path.join(out_dir, key + '.opus')
    if os.path.exists(dst):
        done[0] += 1
        return
    async with sem:
        try:
            mp3 = b''
            async for chunk in edge_tts.Communicate(text, voice, rate=rate).stream():
                if chunk['type'] == 'audio':
                    mp3 += chunk['data']
            if not mp3:
                raise RuntimeError('空音频')
            wav = subprocess.run([FFMPEG, '-hide_banner', '-loglevel', 'error', '-f', 'mp3', '-i', 'pipe:0',
                                  '-ar', '24000', '-ac', '1', '-f', 'wav', '-'], input=mp3,
                                 capture_output=True, check=True).stdout
            x, sr = sf.read(io.BytesIO(wav), dtype='float32')
            y = tidy(x, sr)
            buf = io.BytesIO()
            sf.write(buf, y, 16000, subtype='PCM_16', format='WAV')
            subprocess.run([FFMPEG, '-y', '-loglevel', 'error', '-f', 'wav', '-i', 'pipe:0', '-c:a', 'libopus',
                            '-b:a', '12k', '-application', 'voip', '-frame_duration', '60', '-ac', '1',
                            dst + '.tmp.opus'], input=buf.getvalue(), check=True)
            os.replace(dst + '.tmp.opus', dst)
        except Exception as e:
            done[1] += 1
            if done[1] < 6:
                print('失败', text, e)
        finally:
            done[0] += 1
            if done[0] % 100 == 0:
                print(f'  {done[0]}/{total}')


async def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--book', default='ox3000')
    ap.add_argument('--words', default='')
    ap.add_argument('--voice', default='en-US-AvaNeural')
    ap.add_argument('--lang', default='en', choices=['en', 'ja'])
    ap.add_argument('--rate', default='-10%', help='语速，如 -10% / -15%')
    ap.add_argument('--limit', type=int, default=0)
    ap.add_argument('--concurrency', type=int, default=6)
    a = ap.parse_args()

    if a.words:
        words = [(w.strip(), '') for w in a.words.split(',') if w.strip()] if a.lang == 'ja' else [w.strip() for w in a.words.split(',') if w.strip()]
    else:
        words = words_of_book(a.book, a.lang)
    if a.limit:
        words = words[:a.limit]
    if a.lang == 'ja':
        words = [w for w in words if w[1]]   # 没读音也没假名的（生僻汉字）先跳过
    out_dir = os.path.join(ROOT, 'data', 'audio', short_name(a.voice))
    os.makedirs(out_dir, exist_ok=True)
    print(f'{a.book} {a.voice}（{a.rate}）：{len(words)} 词 → {out_dir}')

    sem = asyncio.Semaphore(a.concurrency)
    done = [0, 0]
    if a.lang == 'ja':
        await asyncio.gather(*(synth_one(w, a.voice, a.rate, out_dir, sem, done, len(words), 'ja', r) for w, r in words))
    else:
        await asyncio.gather(*(synth_one(w, a.voice, a.rate, out_dir, sem, done, len(words)) for w in words))
    print(f'完成 {done[0]}，失败 {done[1]}')


if __name__ == '__main__':
    asyncio.run(main())
