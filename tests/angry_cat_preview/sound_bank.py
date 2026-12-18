"""生成黑猫工位音色和面板字形。构建直接使用已提交的文件。"""
import hashlib
import io
import json
from pathlib import Path
import subprocess
import sys
import urllib.request
import zipfile

import imageio_ffmpeg
import numpy as np
from PIL import ImageFont
from scipy import signal

root = Path(__file__).resolve().parents[2]
assets = root / 'firmware/codex_pet/assets/angry_cat'
headers = root / 'firmware/codex_pet/components/codex_pet/src/generated'
mv = 'hainguyents13/mechvibes/f2866faed9836fccb21fc3bb0b88977c5e8e67ba/soundpacks/'
cream = 'kamillobinski/thock-soundpacks/HEAD/keyboard/novelkeys/tplai/cream/f0cc3d8e-5b1e-4412-a3f0-8a4f70912d0e.zip'


def source(path, sha):
    file = Path(path)
    cache = root / '.build' / file.name
    if file.parent.name.startswith('cherrymx-'):
        suffix = '.json' if file.name == 'config.json' else '-' + file.name
        cache = cache.with_name(file.parent.name + suffix)
    if not cache.exists() or hashlib.sha256(cache.read_bytes()).hexdigest() != sha:
        data = urllib.request.urlopen('https://raw.githubusercontent.com/' + path, timeout=30).read()
        if hashlib.sha256(data).hexdigest() != sha:
            raise ValueError(path)
        cache.parent.mkdir(exist_ok=True)
        cache.write_bytes(data)
    return cache.read_bytes()


def decode(data):
    cmd = [imageio_ffmpeg.get_ffmpeg_exe(), '-v', 'error', '-i', 'pipe:0',
           '-ac', '1', '-ar', '16000', '-f', 'f32le', 'pipe:1']
    return np.frombuffer(subprocess.check_output(cmd, input=data), '<f4').astype(float)


def cut(x, ms, lowpass=5700):
    x = signal.sosfilt(signal.butter(2, [105, lowpass], 'bandpass', fs=16000, output='sos'), x)
    start = max(0, np.argmax(abs(x) > abs(x).max() * .08) - 20)
    x = x[start:start + ms * 16]
    x[:16] *= np.linspace(0, 1, 16)
    x[-160:] *= np.linspace(1, 0, 160)
    return x / abs(x).max()


z = zipfile.ZipFile(io.BytesIO(source(cream, 'd5b666c469e4b13aa3f7ef9d58cd1550522d756ee4f5a5d627e0f2bd3cbd7f67')))
keys = [cut(decode(z.read(f'{i}.wav')), 105, 4250) for i in [1, 2, 3, 4, 5, 201, 301, 401]]
def switch_samples(name, config_sha, audio_sha, lowpass, ms=110):
    path = mv + 'keyboard/cherrymx-' + name + '/'
    timings = json.loads(source(path + 'config.json', config_sha))['definitions']
    track = decode(source(path + 'sound.ogg', audio_sha))
    samples = []
    for key in ['KeyA', 'KeyS', 'KeyD', 'KeyF', 'KeyJ', 'Space', 'Enter', 'Backspace']:
        a, b = timings[key]['timing'][0]  # 只取按下段，避免叠入松键声。
        samples.append(cut(track[int(a*16):int(b*16)], ms, lowpass))
    return samples


clicky = switch_samples('blue-pbt',
    '8f06f895bc2ee4c3c620589c3f198c212fcf7a1da870d6e235e77752cf44f1d2',
    '68d46de5a091e4d6daf468327c87e3e75494e645dacc8d55418d5151aaf84349', 5700, 100)
tap = decode(source(mv + 'mouse/wooden/wooden.mp3', '6c75de7a5424509ac785eacf8e36d67cf50f96e090272321d0d520e85b605d66'))
tap = cut(tap[528*16:570*16], 42)
packs = [keys, [], clicky, [], []]
for i, pitch in enumerate([1, 1.06, .94, 1.12, .9, .68, 1.33, .79]):
    t = np.arange(1600) / 16000
    env = np.minimum(1, t*600) * np.exp(-t*54)
    bubble = np.sin(2*np.pi*pitch*(480*t + 5400*t*t)) * env
    packs[1].append(cut(bubble, 95))
    wood = signal.resample(tap, int(len(tap)*1.35/pitch))
    resonance = np.sin(2*np.pi*pitch*530*t) * env
    packs[3].append(cut(np.pad(wood, (0, len(t)-len(wood))) + .53*resonance, 90, 3600))
    phase = 2*np.pi*(330, 392, 440, 494, 587, 247, 660, 294)[i]*(t+.5*np.maximum(0,t-.028))
    packs[4].append(cut((np.sin(phase)+.22*np.sin(3*phase))*env, 95))

# 既有音色编号用于 USB 和断电保存。新轴只追加，面板顺序由设备独立排列。
packs.extend([
    switch_samples('red-abs',
        'd5fbd9b5a38961fbc68d11cb9724eda971b051a9e291cdec4983391c24648df1',
        '330f91fc14f5a5232594f17058f02603ea67226fafd362fcf94e90463dbdcb40', 5300),
    switch_samples('brown-pbt',
        '9b5014751f85cb40ac3effa57a8d5d05227d7d86bb4d5696a7792e82a95a95d2',
        '10390a4325fe218b005c509cac28c90bdd21c16bfcc303fe57d51d2588efd047', 6100),
    switch_samples('black-pbt',
        '2a1af240f42f542b90604e6f77cecb0d56ea8a8d480f4696f882ec55eaa56a2d',
        '29f3ce7f6b700db7076831ceb2ef8b616652538195690707763563b4a8805b37', 4050),
])


rng = np.random.default_rng(71)
t = np.arange(4800)/16000
noise = rng.normal(size=len(t))
wind = signal.sosfilt(signal.butter(2, [430, 2100], fs=16000, btype='bandpass', output='sos'), noise)
extras = [tap, cut(wind*np.exp(-((t-.052)/.028)**2), 125)]
# 卡通拟音，按黑猫、水豚、熊猫、柴犬、兔子的顺序。
for i, hz in enumerate([415, 179, 140, 228, 100]):
    env = np.exp(-((t-.061)/.042)**2) + .66*np.exp(-((t-.19)/.042)**2)
    phase = np.cumsum(hz*2*np.pi/16000*(1+.35*np.sin(t*34+i)+.055*noise))
    voice = sum(np.sin(k*phase)/k for k in range(1, 6))
    if i == 0:
        voice = .32*voice + .95*wind
    elif i == 4:
        voice = np.zeros_like(t)
        for k in (0, 2100):
            voice[k:k+len(keys[5])] += keys[5]
        env = 1
    else:
        voice = (voice + .42*wind) * (1+.36*np.sin(t*(90+23*i)))
    extras.append(cut(voice*env, 295, 3000))

data = bytearray()
offsets = [0]
gains = [1, .48, .82, .92, .44, .90, .96, .96, .55]
assert len(packs) + 1 == len(gains) and all(len(bank) == 8 for bank in packs)
for bank_id, bank in enumerate(packs + [extras]):
    gain = gains[bank_id]
    for i, clip in enumerate(bank):
        if 5 <= bank_id < len(packs):
            # 收敛录音中的短促尖峰，让小扬声器也能听到敲击后的共鸣。
            clip = np.tanh(1.6 * clip) / np.tanh(1.6)
        level = min(20000, 4100 / np.sqrt(np.mean(clip**2))) * gain
        if bank is extras and i == 1:
            level *= .49
        data.extend(np.rint(clip*level).astype('<i2').tobytes())
        offsets.append(len(data)//2)
meta = ['#pragma once', 'static const unsigned clip_offsets[]={' + ','.join(map(str, offsets)) + '};',
        'static const struct { unsigned off,w,h; } sound_labels[]={']
for i, text in enumerate(['音效','奶油轴','气泡音','青轴','木质键盘','复古街机','红轴','茶轴','黑轴','静音',*'0123456789%']):
    font = ImageFont.truetype(sys.argv[1], 34 if not i else 19 if len(text)==4 else 21)
    mask = font.getmask(text, mode='L')
    meta.append('    {%d,%d,%d},' % (len(data), *mask.size))
    data.extend(bytes(mask))
meta.append('};')
data.extend((assets / 'SOUNDS.md').read_bytes())
(assets / 'sound.bin').write_bytes(data)
(headers / 'sound.h').write_text('\n'.join(meta)+'\n', encoding='utf-8')
print('音效及字形字节数',len(data))
