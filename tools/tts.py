# 单词读音：按书批量合成，Kokoro（kokoro-onnx，CPU 就能跑）→ 去静音、统一音量、16kHz → Opus 12kbps 60ms 帧
# 用法（在装好依赖的 Python 3.11 环境里，见 README 第 9 节"读音"）：
#   python tools/tts.py --book cet4 --voice af_heart        四级，美式女声
#   python tools/tts.py --book n5 --voice jf_alpha          JLPT N5，日语女声
#   python tools/tts.py --book cet4 --limit 20               只合成前 20 个（试听）
#   python tools/tts.py --book cet4 --part 1/4               分 4 份，开 4 个窗口同时跑
#   python tools/tts.py --book n5 --voice vv14              日语用 VOICEVOX（vv + 角色编号，14 = 冥鳴ひまり），要先运行 VOICEVOX ENGINE 的 run.exe
#   python tools/tts.py --voice vv14 --words 雨,飴,橋,箸      只合成指定的词（在整本日语词库里找，做对比试听）
#   只用 CPU：试过 DirectML（11-17），整图跑下来音色偏薄偏亮（1～4kHz 低约 4dB），不能和 CPU 合成的混用
# 输入：data/books*/dict.json、books.json；模型 data/src/kokoro/kokoro-v1.0.onnx、voices-v1.0.bin
# 输出：data/audio/<音色>/<键>.opus，键 = sha1(语言 + "|" + 合成用的文字) 前 16 位；已经有的跳过，断了可以接着跑
#   英语按单词拼写合成（Kokoro 内部转音标，多音词按最常见的读法）；日语按读音（假名）合成，用 misaki + OpenJTalk 转音标，
#   不用 kokoro-onnx 默认的 espeak-ng（它的日语会丢元音）
# VOICEVOX（11-19 加，Kokoro 的日语声调不准）：按汉字写法合成，引擎自己查词典定声调，同音词（橋 / 箸）声调分得开；
#   先核对引擎给出的读音和词库读音，对不上（比如 日本 读成 にほん、词库是 にっぽん）就改用假名合成。
#   键 = sha1("ja|写法|读音")，同音词各有各的文件（Kokoro 的键只用读音，同音词共用）。引擎地址 --vv-url，默认 http://127.0.0.1:50021
#   授权：每个角色条款不同，多数可以商用但要署名"VOICEVOX:角色名"
import argparse, hashlib, io, json, os, subprocess, sys, time, urllib.parse, urllib.request
sys.stdout.reconfigure(encoding='utf-8')
import numpy as np
import soundfile as sf
from scipy.signal import resample_poly

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# ffmpeg：--ffmpeg 指定 > 环境变量 FFMPEG > 这台电脑上的老位置 > PATH 里的 ffmpeg
FFMPEG_OLD = r'C:\Users\LucianXu\ffmpeg\ffmpeg-8.0.1-essentials_build\ffmpeg-8.0.1-essentials_build\bin\ffmpeg.exe'
FFMPEG_DEFAULT = os.environ.get('FFMPEG') or (FFMPEG_OLD if os.path.exists(FFMPEG_OLD) else 'ffmpeg')
LANG = {'a': 'en-us', 'b': 'en-gb', 'j': 'ja', 'v': 'ja'}   # 音色名第一个字母：a 美式、b 英式、j 日语（Kokoro）、vv 日语（VOICEVOX）

def key_of(lang, text):
    return hashlib.sha1((lang + '|' + text).encode('utf-8')).hexdigest()[:16]

def load_book(tag):
    # 在英语、日语两套词书里找这本书；返回（语言组，词条列表）
    for d, group in (('books', 'en'), ('books_ja', 'ja')):
        books = json.load(open(os.path.join(ROOT, 'data', d, 'books.json'), encoding='utf-8'))
        b = next((x for x in books if x['tag'] == tag), None)
        if b:
            dic = json.load(open(os.path.join(ROOT, 'data', d, 'dict.json'), encoding='utf-8'))
            return group, [dic[i] for i in b['words']]
    raise SystemExit('没有这本书：' + tag)

def reading_of(e):
    """日语读音（"いく・ゆく" 这种取第一个）；假名词没有读音字段，返回空"""
    return (e.get('r') or '').split('・')[0]

def text_of(group, e, voice=''):
    """算文件名用的文字。英语用拼写；日语 Kokoro 用读音（没有读音的假名词用写法）；日语 VOICEVOX 用"写法|读音"（同音词分开）"""
    if group == 'en':
        return e['w']
    if voice.startswith('vv'):
        return e['w'] + ('|' + reading_of(e) if reading_of(e) else '')
    return reading_of(e) or e['w']

KANA_V = {}
for _v, _row in zip('アイウエオ', ('アカサタナハマヤラワガザダバパァャヮ', 'イキシチニヒミリギジヂビピィ', 'ウクスツヌフムユルグズヅブプゥュヴ',
                                      'エケセテネヘメレゲゼデベペェ', 'オコソトノホモヨロヲゴゾドボポォョ')):
    for _c in _row:
        KANA_V[_c] = _v

def kana_norm(s):
    """读音比较用：平假名转片假名，长音 ー 换成前一个音的元音，オウ → オオ、エイ → エエ，ヅ / ヂ / ヲ 归到 ズ / ジ / オ，去掉符号"""
    s = ''.join(chr(ord(c) + 0x60) if 'ぁ' <= c <= 'ゖ' else c for c in s)
    s = s.replace('ヅ', 'ズ').replace('ヂ', 'ジ').replace('ヲ', 'オ')
    out = []
    for c in s:
        if not ('ァ' <= c <= 'ヺ' or c == 'ー'):
            continue
        prev = KANA_V.get(out[-1]) if out else None
        if c == 'ー' and prev:
            c = prev
        elif c == 'ウ' and prev == 'オ':
            c = 'オ'
        elif c == 'イ' and prev == 'エ':
            c = 'エ'
        out.append(c)
    return ''.join(out)

class VoiceVox:
    """VOICEVOX ENGINE 的 HTTP 接口：/audio_query 拿读音和声调，/synthesis 出 wav"""
    def __init__(self, url, speaker):
        self.url, self.spk = url.rstrip('/'), speaker

    def _post(self, path, body=None):
        req = urllib.request.Request(self.url + path, data=json.dumps(body).encode('utf-8') if body is not None else b'',
                                     headers={'Content-Type': 'application/json'}, method='POST')
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.read()

    def query(self, text):
        return json.loads(self._post(f'/audio_query?text={urllib.parse.quote(text)}&speaker={self.spk}'))

    def synth(self, e):
        """按写法合成，读音和词库对不上就改用假名；返回（采样, 采样率, 用的是哪种文字）"""
        w, r = e['w'], reading_of(e)
        q, used = self.query(w), 'kanji'
        got = ''.join(m['text'] for ap in q['accent_phrases'] for m in ap['moras'])
        if r and kana_norm(got) != kana_norm(r):
            q, used = self.query(r), 'kana（引擎读成 ' + got + '）'
        q['outputSamplingRate'] = 24000
        q['prePhonemeLength'], q['postPhonemeLength'] = 0.1, 0.1
        x, sr = sf.read(io.BytesIO(self._post(f'/synthesis?speaker={self.spk}', q)), dtype='float32')
        return x, sr, used

def tidy(x, sr):
    """去直流 + 去首尾静音（-44dB 5ms 窗，前后留 25ms 护边）+ RMS 响度均衡(-14dBFS)与软限幅(-1dBFS) + 6ms 淡入淡出 + 24k→16k"""
    x = x.astype(np.float32)
    if len(x) == 0:
        return x
    x = x - np.mean(x)
    peak = np.max(np.abs(x)) or 1.0
    f = max(1, int(sr * 0.005))
    n = len(x) // f
    if n > 0:
        rms = np.sqrt(np.mean(x[:n * f].reshape(n, f) ** 2, axis=1))
        on = np.where(rms > peak * 10 ** (-44 / 20))[0]
        if len(on):
            x = x[max(0, on[0] * f - int(sr * 0.025)):min(len(x), (on[-1] + 1) * f + int(sr * 0.025))]
    # RMS 响度统一到 -14 dBFS（上限 +12 dB），再用 tanh 软限幅到 -1 dBFS，避免单点爆破音把整词拉轻
    active_rms = float(np.sqrt(np.mean(x ** 2))) or 1e-6
    gain = min(10 ** (-14 / 20) / active_rms, 10 ** (12 / 20))
    x = x * gain
    limit = 10 ** (-1 / 20)
    x = limit * np.tanh(x / limit)
    fade = min(int(sr * 0.006), len(x) // 2)
    if fade > 0:
        ramp = np.linspace(0, 1, fade, dtype=np.float32)
        x[:fade] *= ramp
        x[len(x) - fade:] *= ramp[::-1]
    return resample_poly(x, 2, 3).astype(np.float32) if sr == 24000 else x

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--book', default='')
    ap.add_argument('--words', default='', help='只合成这些词（逗号分隔的写法），在整套词库里找，不用 --book')
    ap.add_argument('--vv-url', default='http://127.0.0.1:50021')
    ap.add_argument('--speed', type=float, default=1.0, help='语速，0.85 更从容（默认 1.0）')
    ap.add_argument('--voice', default='af_heart')
    ap.add_argument('--limit', type=int, default=0)
    ap.add_argument('--part', default='1/1')
    ap.add_argument('--ffmpeg', default=FFMPEG_DEFAULT)
    a = ap.parse_args()
    lang = LANG[a.voice[0]]
    if a.words:
        group = 'ja' if lang == 'ja' else 'en'
        dic = json.load(open(os.path.join(ROOT, 'data', 'books_ja' if group == 'ja' else 'books', 'dict.json'), encoding='utf-8'))
        want = [w.strip() for w in a.words.replace('，', ',').split(',') if w.strip()]
        words = [e for w in want for e in dic if e['w'] == w]
        missing = [w for w in want if not any(e['w'] == w for e in dic)]
        if missing:
            print('词库里没有：' + '、'.join(missing))
        a.book = '指定的词'
    elif a.book:
        group, words = load_book(a.book)
    else:
        raise SystemExit('要给 --book 或 --words')
    if (group == 'ja') != (lang == 'ja'):
        raise SystemExit(f'书 {a.book} 是{"日语" if group == "ja" else "英语"}，音色 {a.voice} 对不上')
    if a.limit:
        words = words[:a.limit]
    i, n = map(int, a.part.split('/'))
    words = words[i - 1::n]
    out = os.path.join(ROOT, 'data', 'audio', a.voice)
    os.makedirs(out, exist_ok=True)
    todo = [(e, text_of(group, e, a.voice)) for e in words]
    todo = [(e, t) for e, t in todo if not os.path.exists(os.path.join(out, key_of(lang, t) + '.opus'))]
    print(f'{a.book} {a.voice}：{len(words)} 词，已有 {len(words) - len(todo)}，要合成 {len(todo)}')
    if not todo:
        return

    vv = k = g2p = None
    if a.voice.startswith('vv'):
        vv = VoiceVox(a.vv_url, int(a.voice[2:]))
        try:
            vv._post('/initialize_speaker?speaker=%d&skip_reinit=true' % vv.spk)
        except Exception as ex:
            raise SystemExit(f'连不上 VOICEVOX ENGINE（{a.vv_url}），先运行 run.exe：{ex}')
    else:
        from kokoro_onnx import Kokoro
        m = os.path.join(ROOT, 'data', 'src', 'kokoro')
        model, voices = os.path.join(m, 'kokoro-v1.0.onnx'), os.path.join(m, 'voices-v1.0.bin')
        # 明确只用 CPU：kokoro-onnx 发现装了 onnxruntime-directml / -gpu 会自动上显卡，合成出来的音色不一样
        import onnxruntime as rt
        k = Kokoro.from_session(rt.InferenceSession(model, providers=['CPUExecutionProvider']), voices)
        if lang == 'ja':
            from misaki import ja
            g2p = ja.JAG2P()
        else:
            from misaki import en
            g2p = en.G2P(trf=False, british=a.voice.startswith('b'))   # 美音/英音按音色首字母选

    # 念错的词单独修：data/audio/override.txt 一行「词=念法」，念法写能读对的拼写（如 read=reed）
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

    t0, fails, kana_used = time.time(), [], []
    for j, (e, text) in enumerate(todo):
        try:
            if vv:
                samples, sr, used = vv.synth(e)
                if used != 'kanji':
                    kana_used.append(f'{e["w"]}（词库 {reading_of(e)}，{used}）')
            elif g2p:
                samples, sr = k.create(g2p(text)[0], voice=a.voice, speed=a.speed, is_phonemes=True)
            else:
                ipa = g2p(override.get(text.strip().lower(), text))[0]
                samples, sr = k.create(ipa, voice=a.voice, speed=a.speed, is_phonemes=True)
            buf = io.BytesIO()
            sf.write(buf, tidy(samples, sr), 16000, subtype='PCM_16', format='WAV')
            dst = os.path.join(out, key_of(lang, text) + '.opus')
            subprocess.run([a.ffmpeg, '-y', '-loglevel', 'error', '-f', 'wav', '-i', 'pipe:0', '-c:a', 'libopus', '-b:a', '20k',
                            '-application', 'lowdelay', '-frame_duration', '40', '-ac', '1', dst + '.tmp.opus'],
                           input=buf.getvalue(), check=True)
            os.replace(dst + '.tmp.opus', dst)   # 写完再改名，中途断了不会留下半个文件
        except Exception as ex:
            fails.append(f'{e["w"]}（{ex}）')
        if (j + 1) % 50 == 0 or j + 1 == len(todo):
            el = time.time() - t0
            print(f'  {j + 1}/{len(todo)}  {el / (j + 1):.2f}s/词  还要约 {el / (j + 1) * (len(todo) - j - 1) / 60:.0f} 分钟', flush=True)
    if kana_used:
        print(f'读音和词库对不上、改用假名合成的 {len(kana_used)} 个：' + '；'.join(kana_used[:30]))
    if fails:
        print(f'失败 {len(fails)} 个：' + '；'.join(fails[:20]))

if __name__ == '__main__':
    main()
