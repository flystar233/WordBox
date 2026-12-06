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
from tts import FFMPEG_DEFAULT, key_of, tidy  # 复用去静音/归一化/降采样  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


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
        # 全假名的词没有独立读音，就用词本身当读音（和 audiopack.js 的 readingOf(e) || e.w 一致，多读音取第一个）
        r = (e.get('r') or '').split('・')[0] or (w if all('\u3040' <= c <= '\u30ff' for c in w) else '')
        out.append((w, r) if lang == 'ja' else w)
    return out


async def synth_one(text, voice, rate, out_dir, sem, done, total, lang='en', reading='', ffmpeg=FFMPEG_DEFAULT,
                    bitrate='20k', application='lowdelay', frame_duration='40', speak_text=None):
    key = key_of('ja', reading) if lang == 'ja' else key_of('en-us', text)   # 和 audiopack.js 的 readingOf(e) || e.w 对齐
    dst = os.path.join(out_dir, key + '.opus')
    if os.path.exists(dst):
        done[0] += 1
        return
    spoken = speak_text or text
    async with sem:
        try:
            mp3 = b''
            async for chunk in edge_tts.Communicate(spoken, voice, rate=rate).stream():
                if chunk['type'] == 'audio':
                    mp3 += chunk['data']
            if not mp3:
                raise RuntimeError('空音频')
            wav = subprocess.run([ffmpeg, '-hide_banner', '-loglevel', 'error', '-f', 'mp3', '-i', 'pipe:0',
                                  '-ar', '24000', '-ac', '1', '-f', 'wav', '-'], input=mp3,
                                 capture_output=True, check=True).stdout
            x, sr = sf.read(io.BytesIO(wav), dtype='float32')
            y = tidy(x, sr)
            buf = io.BytesIO()
            sf.write(buf, y, 16000, subtype='PCM_16', format='WAV')
            subprocess.run([ffmpeg, '-y', '-loglevel', 'error', '-f', 'wav', '-i', 'pipe:0', '-c:a', 'libopus',
                            '-b:a', bitrate, '-application', application, '-frame_duration', str(frame_duration), '-ac', '1',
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
    scope = ap.add_mutually_exclusive_group()
    scope.add_argument('--book', default='ox3000')
    scope.add_argument('--all-english', action='store_true', help='生成所有英语词书，跨书去重并跳过已有音频')
    scope.add_argument('--all-japanese', action='store_true', help='生成所有日语词书，按读音去重并跳过已有音频')
    scope.add_argument('--words', default='')
    ap.add_argument('--voice', default='en-US-AvaNeural')
    ap.add_argument('--lang', default='en', choices=['en', 'ja'])
    ap.add_argument('--rate', default='-10%', help='语速，如 -10%% / -15%%')   # 3.13+ argparse 要求转义 %
    ap.add_argument('--bitrate', default='20k', help='Opus 码率（默认 20k）')
    ap.add_argument('--application', default='lowdelay', choices=['voip', 'audio', 'lowdelay'], help='Opus 编码模式（默认 lowdelay/CELT）')
    ap.add_argument('--frame-duration', default='40', help='Opus 包长 ms（默认 40）')
    ap.add_argument('--limit', type=int, default=0)
    ap.add_argument('--concurrency', type=int, default=6)
    ap.add_argument('--ffmpeg', default=FFMPEG_DEFAULT)
    ap.add_argument('--output-dir', help='输出目录；不同语速/编码建议使用独立目录')
    a = ap.parse_args()
    if a.concurrency < 1:
        ap.error('--concurrency 必须大于 0')
    if a.all_english and a.lang != 'en':
        ap.error('--all-english 只适用于英语')
    if a.all_japanese and a.lang != 'ja':
        ap.error('--all-japanese 只适用于日语（需传 --lang ja）')

    if a.all_english:
        import json
        with open(os.path.join(ROOT, 'data', 'books', 'books.json'), encoding='utf-8') as f:
            books = json.load(f)
        words = list(dict.fromkeys(word for book in books for word in words_of_book(book['tag'])))
    elif a.all_japanese:
        import json
        with open(os.path.join(ROOT, 'data', 'books_ja', 'books.json'), encoding='utf-8') as f:
            books = json.load(f)
        words = [pair for book in books for pair in words_of_book(book['tag'], 'ja')]
    elif a.words:
        words = [(w.strip(), w.strip()) for w in a.words.split(',') if w.strip()] if a.lang == 'ja' else [w.strip() for w in a.words.split(',') if w.strip()]
    else:
        words = words_of_book(a.book, a.lang)
    if a.lang == 'ja':
        # 没读音也没假名的先跳过；按读音去重，避免同音词并发写同一个 .tmp.opus
        seen = {}
        for w, r in words:
            if r and r not in seen:
                seen[r] = (w, r)
        words = list(seen.values())
    if a.limit:
        words = words[:a.limit]
    out_dir = a.output_dir or os.path.join(ROOT, 'data', 'audio', short_name(a.voice))
    os.makedirs(out_dir, exist_ok=True)
    label = '全部英语词书' if a.all_english else '全部日语词书' if a.all_japanese else a.book
    print(f'{label} {a.voice}（{a.rate}）：{len(words)} 词 → {out_dir}')

    # 念错的词可写在 data/audio/override.txt（一行「词=念法」），键仍按原词/原读音算
    override = {}
    ovp = os.path.join(ROOT, 'data', 'audio', 'override.txt')
    if os.path.exists(ovp):
        with open(ovp, encoding='utf-8') as f:
            for line in f:
                line = line.strip()
                if not line or line.startswith('#') or '=' not in line:
                    continue
                k_, v_ = line.split('=', 1)
                override[k_.strip().lower()] = v_.strip()

    sem = asyncio.Semaphore(a.concurrency)
    done = [0, 0]
    if a.lang == 'ja':
        await asyncio.gather(*(synth_one(w, a.voice, a.rate, out_dir, sem, done, len(words), 'ja', r,
                                         ffmpeg=a.ffmpeg, bitrate=a.bitrate, application=a.application,
                                         frame_duration=a.frame_duration, speak_text=override.get(w.lower())) for w, r in words))
    else:
        await asyncio.gather(*(synth_one(w, a.voice, a.rate, out_dir, sem, done, len(words),
                                         ffmpeg=a.ffmpeg, bitrate=a.bitrate, application=a.application,
                                         frame_duration=a.frame_duration, speak_text=override.get(w.lower())) for w in words))
    print(f'共处理 {done[0]}，失败 {done[1]}')
    if done[1]:
        raise SystemExit(1)


if __name__ == '__main__':
    asyncio.run(main())
