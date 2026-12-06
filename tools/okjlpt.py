# OK JLPT 单词表爬虫
# 用法：python tools/okjlpt.py n5           只抓列表页（9 页，805 词）
#       python tools/okjlpt.py n5 --detail  再逐词抓详情页：词性、词性标签、例句、真题、教材出处
#       python tools/okjlpt.py n5 --audio   下载每个词的读音 mp3（断了可以重跑，已下载的跳过）
#       python tools/okjlpt.py n5 --opus    把 mp3 转成固件用的 Opus（同上，已转换的跳过）
#       python tools/okjlpt.py n5 --detail --audio --opus
# 输出：data/src/jlpt/okjlpt/<level>.csv    word,reading,meaning,pos,tested,papers,example,exampleCn,id
#       data/src/jlpt/okjlpt/<level>.json   同上（数组，便于按字段取），另带：
#         pos        词性代码（名 / 動3 / イ形 / 副 …，可能多个用 · 连）
#         tags       原始标签串（N5 · イ形 · 高频）
#         example    例句日文（振假名已去掉，词用【】标出）
#         exampleCn  例句中文
#         exam       [{y 年月, t 题型, s 句子}] 真题里考过的句子
#         books      ["《大家的日语 第2版》第 8 课", …] 教材出处
#       data/audio/okjlpt/<id>.mp3          读音，VOICEVOX 合成，320kbps 48kHz 单声道，约 40KB/词
#       data/audio/okjlpt_opus/<id>.opus    同上转码：16kHz 单声道 Opus 20kbps lowdelay 40ms 帧，约 2.4KB/词
#
# Opus 转码复用 tts.py 的 tidy()：去首尾静音 + RMS 均衡到 -14dBFS + 软限幅 + 6ms 淡入淡出。
# okjlpt 的 mp3 首尾静音很重（起きる 1.10s 里 0.39s 是空白），tidy 去掉后体积和整本音量都正常了。
#
# 数据来源：okjlpt.com 的单词列表页（/zh-Hans/n5/vocab/page/N，每页 100 词）。
# 列表页的 RSC 载荷里已经带 id/word/reading/tier/meaning/tested/papers 全字段，
# 不用抓 800 多个详情页；释义是简体中文，reading 是平假名。
# 详情页额外有词性标签和带振假名的例句，只有加 --detail 才抓（每词一次请求）。
#
# 读音：详情页播放按钮的 tts 对象 {kind:"word", id} 里那个 id 就是词表的 id，
# 所以列表页抓完就能直接拼出全部音频地址，不用碰详情页。
#   https://api.okjlpt.com/v1/tts/word/<id>  →  302  →  assets.okjlpt.com/tts/voicevox/v2/<id>.mp3
# 直接打 assets 的直链，省一次跳转。例句音频在另一个命名空间（ja-jp-chirp3-hd-orus，Google 的音色）。
import io
import json
import os
import re
import subprocess
import sys
import time
import urllib.parse
import urllib.request
from pathlib import Path

BASE = 'https://okjlpt.com'
UA = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0 Safari/537.36'
ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'data' / 'src' / 'jlpt' / 'okjlpt'
AUDIO = ROOT / 'data' / 'audio' / 'okjlpt'
OPUS = ROOT / 'data' / 'audio' / 'okjlpt_opus'
TTS = 'https://assets.okjlpt.com/tts/voicevox/v2/{id}.mp3'
DELAY = 0.5          # 每次请求间隔，别把人家站点打挂

# 和 tts.py / tts_edge.py 的默认一致：20kbps lowdelay（纯 CELT）40ms 帧，固件那套解码器就吃这个
OPUS_BITRATE = '20k'
OPUS_APPLICATION = 'lowdelay'
OPUS_FRAME = '40'
FFMPEG = os.environ.get('FFMPEG') or 'ffmpeg'

ROW = re.compile(
    r'\\"id\\":\\"(?P<id>[^"\\]+)\\",'
    r'\\"word\\":\\"(?P<word>[^"\\]*)\\",'
    r'\\"reading\\":\\"(?P<reading>[^"\\]*)\\",'
    r'\\"level\\":\\"(?P<level>[^"\\]*)\\",'
    r'\\"tier\\":\\"(?P<tier>[^"\\]*)\\",'
    r'\\"meaning\\":\\"(?P<meaning>[^"\\]*)\\",'
    r'\\"tested\\":(?P<tested>\d+),'
    r'\\"papers\\":(?P<papers>\d+)'
)


def fetch(url, tries=4):
    """带重试的 GET，返回 bytes。站点会偶发读超时，重试几次基本都能过。"""
    for i in range(tries):
        try:
            req = urllib.request.Request(url, headers={'User-Agent': UA})
            with urllib.request.urlopen(req, timeout=60) as r:
                return r.read()
        except Exception as e:
            if i == tries - 1:
                raise
            print(f'  {type(e).__name__}，2 秒后重试（{i + 1}/{tries - 1}）')
            time.sleep(2)


def get(url, tries=4):
    return fetch(url, tries).decode('utf-8')


def unesc(s):
    return (s.replace('&quot;', '"').replace('&amp;', '&')
             .replace('&lt;', '<').replace('&gt;', '>').replace('&#x27;', "'"))


def crawl(level):
    words, seen, page = [], set(), 1
    while True:
        url = f'{BASE}/zh-Hans/{level}/vocab' + ('' if page == 1 else f'/page/{page}')
        html = get(url)
        rows = [{k: unesc(v) for k, v in m.groupdict().items()} for m in ROW.finditer(html)]
        new = [r for r in rows if r['id'] not in seen]
        print(f'  page {page}: {len(rows)} 条，新增 {len(new)}')
        if not new:
            break
        for r in new:
            seen.add(r['id'])
            words.append(r)
        page += 1
        time.sleep(DELAY)
    return words


def _text(frag):
    """HTML 片段 → 纯文本：去振假名、去标签、还原实体、压空白"""
    s = re.sub(r'<rt>.*?</rt>', '', frag, flags=re.S)      # 振假名不要，句子本身已经有假名
    s = re.sub(r'<[^>]+>', '', s)
    s = unesc(s)
    return re.sub(r'\s+', ' ', s).strip()


def detail(level, word, reading=None):
    """详情页 → 词性、例句、真题、教材出处

    页面结构（2026-12 实测）：
      <p class="v-hero-tags">N5 · イ形 · 高频</p>            词性标签
      <p class="v-vw-jp">…<mark class="v-ex-mark">安い</mark>…</p>  例句日文，目标词在 mark 里，汉字带 rt 振假名
      <p class="v-vw-tr">这家店的面包很便宜。</p>             例句中文
      <div class="v-vw-test"><span class="v-vw-y">2012年12月</span>
           <span class="v-chip v-gold">汉字读法</span>
           <span class="v-vw-s">この　コートは　<u>安い</u>ですね。</span></div>   真题
      <p class="v-meta">出现在 <a …>《大家的日语 第2版》第 8 课</a> · …</p>      教材
    """
    from html import unescape

    slug = f'{word}-{reading}' if reading else word
    html = get(f'{BASE}/zh-Hans/{level}/vocab/' + urllib.parse.quote(slug, safe=''))
    if reading:
        title = re.search(r'<title>(.*?)</title>', html, re.S)
        if not title or not unescape(title.group(1)).startswith(f'{word}（{reading}）'):
            raise ValueError(f'详情页与指定读音不符：{word}（{reading}）')
    tags_m = re.search(r'class="v-hero-tags">([^<]*)<', html)
    tags = tags_m.group(1).strip() if tags_m else ''
    # 标签形如 "N5 · イ形 · 高频"：第一个是级别、最后一个是频率，中间的都是词性
    parts = [p.strip() for p in tags.split('·') if p.strip()]
    pos = '·'.join(parts[1:-1]) if len(parts) > 2 else (parts[1] if len(parts) == 2 else '')

    jp = re.search(r'class="v-vw-jp"[^>]*>(.*?)</p>', html, re.S)
    cn = re.search(r'class="v-vw-tr"[^>]*>([^<]*)<', html, re.S)
    example = ''
    if jp:
        # mark 里的目标词换成【】，例句卡上要能一眼看到考的是哪个词
        frag = re.sub(r'<mark class="v-ex-mark">(.*?)</mark>',
                      lambda m: '【' + _text(m.group(1)) + '】', jp.group(1), flags=re.S)
        example = _text(frag)
    example_cn = unesc(cn.group(1)).strip() if cn else ''

    exam = [{'y': unesc(y).strip(), 't': unesc(t).strip(), 's': _text(s)}
            for y, t, s in re.findall(
                r'<span class="v-vw-y">([^<]*)</span>'
                r'<span class="v-chip v-gold">([^<]*)</span>'
                r'<span class="v-vw-s"[^>]*>(.*?)</span>', html, re.S)]

    meta = re.search(r'class="v-meta"[^>]*>(.*?)</p>', html, re.S)
    books = [unesc(b).strip() for b in re.findall(r'<a href="/zh-Hans/vocab/books/[^"]*">([^<]*)</a>',
                                                  meta.group(1) if meta else '')]
    return pos, tags, example, example_cn, exam, books


def download_audio(words):
    """每个词一个 mp3，按 id 命名。已有的跳过，断了重跑就接着下。"""
    AUDIO.mkdir(parents=True, exist_ok=True)
    ok = skip = 0
    bad = []
    for i, w in enumerate(words, 1):
        dst = AUDIO / f"{w['id']}.mp3"
        if dst.exists() and dst.stat().st_size > 1000:
            skip += 1
            continue
        try:
            data = fetch(TTS.format(id=w['id']), tries=5)
            if len(data) < 1000 or not data.startswith(b'ID3'):
                raise ValueError(f'不像 mp3（{len(data)} 字节，头 {data[:4]!r}）')
            dst.write_bytes(data)
            ok += 1
        except Exception as e:
            bad.append((w['word'], str(e)[:60]))
        if i % 50 == 0:
            print(f'  音频 {i}/{len(words)}（新下 {ok}，已有 {skip}，失败 {len(bad)}）')
        time.sleep(DELAY)
    total = sum(p.stat().st_size for p in AUDIO.glob('*.mp3'))
    print(f'音频 {AUDIO}：新下 {ok}，跳过 {skip}，失败 {len(bad)}；'
          f'共 {len(list(AUDIO.glob("*.mp3")))} 个，{total / 1048576:.1f} MB')
    for word, err in bad:
        print(f'  失败 {word}: {err}')
    return bad


def decode_mp3(path):
    """mp3 → float32 单声道 16kHz。okjlpt 的源本身就是 48kHz，这里一次降到 16kHz。"""
    import numpy as np
    import soundfile as sf
    wav = subprocess.run([FFMPEG, '-hide_banner', '-loglevel', 'error', '-f', 'mp3', '-i', str(path),
                          '-ar', '16000', '-ac', '1', '-f', 'wav', 'pipe:1'],
                         capture_output=True, check=True).stdout
    x, sr = sf.read(io.BytesIO(wav), dtype='float32')
    return x, sr


def to_opus(words):
    """mp3 → 固件用的 Ogg Opus。走 tts.py 的 tidy()，和现有英语/日语包听感对齐。"""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from tts import tidy   # 只为了复用这一个函数；tts.py 顶部 import 的重依赖这里都用不上

    OPUS.mkdir(parents=True, exist_ok=True)
    ok = skip = 0
    bad = []
    for i, w in enumerate(words, 1):
        src = AUDIO / f"{w['id']}.mp3"
        dst = OPUS / f"{w['id']}.opus"
        if dst.exists() and dst.stat().st_size > 200:
            skip += 1
            continue
        if not src.exists():
            bad.append((w['word'], 'mp3 不在，先跑 --audio'))
            continue
        try:
            x, sr = decode_mp3(src)
            y = tidy(x, sr)
            if len(y) < 400:                      # 约 25ms，说明整段被判成静音
                raise ValueError(f'去静音后只剩 {len(y)} 采样')
            buf = io.BytesIO()
            import soundfile as sf
            sf.write(buf, y, 16000, subtype='PCM_16', format='WAV')
            tmp = dst.with_suffix('.tmp.opus')
            subprocess.run([FFMPEG, '-y', '-hide_banner', '-loglevel', 'error', '-f', 'wav', '-i', 'pipe:0',
                            '-c:a', 'libopus', '-b:a', OPUS_BITRATE, '-application', OPUS_APPLICATION,
                            '-frame_duration', OPUS_FRAME, '-ac', '1', str(tmp)],
                           input=buf.getvalue(), check=True)
            tmp.replace(dst)                      # 写完再改名，中途断了不留半个文件
            ok += 1
        except Exception as e:
            bad.append((w['word'], str(e)[:70]))
        if i % 50 == 0:
            print(f'  Opus {i}/{len(words)}（新转 {ok}，已有 {skip}，失败 {len(bad)}）')

    files = list(OPUS.glob('*.opus'))
    total = sum(p.stat().st_size for p in files)
    print(f'Opus {OPUS}：新转 {ok}，跳过 {skip}，失败 {len(bad)}；'
          f'共 {len(files)} 个，{total / 1048576:.2f} MB，平均 {total // max(len(files), 1)} 字节/词')
    for word, err in bad:
        print(f'  失败 {word}: {err}')
    return bad


PROGRESS = ROOT / 'data' / 'src' / 'jlpt' / 'okjlpt' / 'progress.log'


def progress(msg):
    """打印并追加到进度日志，方便随时查看跑了多少、跑到哪。"""
    line = f'[{time.strftime("%H:%M:%S")}] {msg}'
    print(line, flush=True)
    try:
        PROGRESS.parent.mkdir(parents=True, exist_ok=True)
        with open(PROGRESS, 'a', encoding='utf-8') as f:
            f.write(line + '\n')
    except Exception:
        pass


def main():
    level = (sys.argv[1] if len(sys.argv) > 1 else 'n5').lower()
    with_detail = '--detail' in sys.argv
    with_audio = '--audio' in sys.argv
    with_opus = '--opus' in sys.argv
    progress(f'开始抓 JLPT {level.upper()} 单词表')
    words = crawl(level)
    progress(f'词表完成：{len(words)} 词')

    if with_detail:
        base_json = OUT / f'{level}.json'
        old = {}
        if base_json.exists():                      # 先读旧的，词性/例句已经抓到的就不重复请求
            try:
                old = {r['id']: r for r in json.loads(base_json.read_text(encoding='utf-8'))}
            except Exception:
                pass
        from collections import Counter
        spellings = Counter(w['word'] for w in words)
        fetched = skipped = 0
        t0 = time.time()
        for i, w in enumerate(words, 1):
            prev = old.get(w['id'], {})
            reading = w['reading'] if spellings[w['word']] > 1 else None
            if prev.get('tags') and 'exam' in prev and (reading is None or prev.get('detailReading') == reading):
                for k in ('pos', 'tags', 'example', 'exampleCn', 'exam', 'books', 'detailReading'):
                    if k in prev:
                        w[k] = prev[k]
                skipped += 1
                continue
            try:
                w['pos'], w['tags'], w['example'], w['exampleCn'], w['exam'], w['books'] = \
                    detail(level, w['word'], reading)
                if reading is not None:
                    w['detailReading'] = reading
                fetched += 1
            except Exception as e:
                progress(f'详情失败 {w["word"]}: {str(e)[:70]}')
            if i % 10 == 0:
                el = time.time() - t0
                eta = el / max(fetched, 1) * (len(words) - i) / 60
                progress(f'{level.upper()} 详情 {i}/{len(words)}（新抓 {fetched}，沿用 {skipped}，'
                         f'预计还要 {eta:.0f} 分钟）')
            time.sleep(DELAY)
        progress(f'{level.upper()} 详情完成：新抓 {fetched}，沿用已有 {skipped}')

    OUT.mkdir(parents=True, exist_ok=True)
    cols = ['word', 'reading', 'meaning', 'pos', 'tested', 'papers', 'example', 'exampleCn', 'id']
    csv_path, json_path = OUT / f'{level}.csv', OUT / f'{level}.json'
    import csv as _csv
    with csv_path.open('w', encoding='utf-8', newline='') as f:
        w = _csv.writer(f)
        w.writerow(cols)
        for r in words:
            w.writerow([r.get(c, '') for c in cols])
    json_path.write_text(json.dumps(words, ensure_ascii=False, indent=1), encoding='utf-8')

    if with_detail:
        have_ex = sum(1 for r in words if r.get('example'))
        have_exam = sum(1 for r in words if r.get('exam'))
        have_book = sum(1 for r in words if r.get('books'))
        progress(f'{level.upper()} 例句 {have_ex}/{len(words)}，真题 {have_exam}，教材 {have_book}')

    kana = re.compile(r'^[぀-ヿー〜～]+$')
    bad = [r for r in words if not kana.match(r['reading'])]
    progress(f'{level.upper()} 写入完成 → {csv_path.name}')
    print(f'读音不是纯假名的 {len(bad)} 条' + (': ' + ', '.join(r["word"] for r in bad[:10]) if bad else ''))

    if with_audio:
        download_audio(words)
    if with_opus:
        to_opus(words)


if __name__ == '__main__':
    main()
