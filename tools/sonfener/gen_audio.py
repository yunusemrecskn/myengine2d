#!/usr/bin/env python3
"""Son Fener — ses efektleri (WAV) ve müzik (MP3) sentezi.

    python3 tools/sonfener/gen_audio.py

Yalnız numpy kullanır; müzik ffmpeg (libmp3lame) ile MP3'e çevrilir. Çıktı
belirlenimlidir. Efektler templates/sonfener/sfx/, müzik templates/sonfener/music/.
Müzik parçaları kesintisiz döngüdür: yankı kuyruğu parçanın başına sarılır.
"""
import math
import os
import shutil
import subprocess
import sys
import tempfile
import wave

import numpy as np

ROOT = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
                    "templates", "sonfener")
SR = 44100


# ══════════════════════════════════════════════════════════════════════════════
#  Temel parçalar
# ══════════════════════════════════════════════════════════════════════════════
def n_of(sec):
    return int(round(sec * SR))


def phase_of(freq, n):
    f = np.broadcast_to(np.asarray(freq, dtype=np.float64), (n,))
    return 2 * np.pi * np.cumsum(f) / SR


def osc(freq, sec, kind="sine", phase=0.0):
    n = n_of(sec)
    ph = phase_of(freq, n) + phase
    if kind == "sine":
        return np.sin(ph)
    if kind == "square":
        return np.tanh(4.0 * np.sin(ph))
    if kind == "saw":
        return 2.0 * ((ph / (2 * np.pi)) % 1.0) - 1.0
    if kind == "tri":
        s = 2.0 * ((ph / (2 * np.pi)) % 1.0) - 1.0
        return 2.0 * np.abs(s) - 1.0
    raise ValueError(kind)


def env_adsr(n, a, d, s, r):
    """a, d, r saniye; s seviye. Süre n örnek (release sona dahil)."""
    e = np.zeros(n)
    na, nd, nr = n_of(a), n_of(d), n_of(r)
    ns = max(0, n - na - nd - nr)
    i = 0
    if na:
        e[i:i + na] = np.linspace(0, 1, na, endpoint=False)
    i += na
    if nd:
        e[i:i + nd] = np.linspace(1, s, nd, endpoint=False)
    i += nd
    e[i:i + ns] = s
    i += ns
    if nr and i < n:
        e[i:] = np.linspace(s, 0, n - i)
    return e[:n]


def decay(n, tau):
    return np.exp(-np.arange(n) / (tau * SR))


def noise(n, rng):
    return rng.uniform(-1, 1, n)


def spectral(x, fn):
    """FFT ile sabit filtre: fn(frekans dizisi) → genlik."""
    X = np.fft.rfft(x)
    f = np.fft.rfftfreq(len(x), 1.0 / SR)
    return np.fft.irfft(X * fn(f), len(x))


def lowpass(x, fc, order=2):
    return spectral(x, lambda f: 1.0 / np.sqrt(1.0 + (f / fc) ** (2 * order)))


def highpass(x, fc, order=2):
    return spectral(x, lambda f: 1.0 / np.sqrt(1.0 + (fc / np.maximum(f, 1e-3)) ** (2 * order)))


def bandpass(x, fc, q=2.0):
    bw = fc / q
    return spectral(x, lambda f: 1.0 / np.sqrt(1.0 + ((f - fc) / bw) ** 2))


def comb(x, delay, g):
    d = max(1, n_of(delay))
    y = x.copy()
    for s in range(d, len(y), d):
        e = min(len(y), s + d)
        y[s:e] += g * y[s - d:e - d]
    return y


def allpass(x, delay, g):
    d = max(1, n_of(delay))
    y = np.zeros_like(x)
    xd = np.concatenate([np.zeros(d), x[:-d]])
    y[:d] = -g * x[:d]
    for s in range(d, len(y), d):
        e = min(len(y), s + d)
        y[s:e] = -g * x[s:e] + xd[s:e] + g * y[s - d:e - d]
    return y


def reverb(x, room=0.82, wet=0.35, damp=5000.0):
    combs = [0.0297, 0.0371, 0.0411, 0.0437, 0.0503, 0.0571]
    acc = np.zeros_like(x)
    for i, d in enumerate(combs):
        acc += comb(x, d, room * (0.98 - 0.02 * i))
    acc /= len(combs)
    acc = allpass(acc, 0.005, 0.7)
    acc = allpass(acc, 0.0017, 0.7)
    acc = lowpass(acc, damp, 1)
    return x * (1 - wet) + acc * wet


def normalize(x, peak=0.89):
    m = np.max(np.abs(x))
    return x * (peak / m) if m > 0 else x


def fade(x, a=0.002, r=0.01):
    na, nr = n_of(a), n_of(r)
    x = x.copy()
    if na:
        x[:na] *= np.linspace(0, 1, na)
    if nr:
        x[-nr:] *= np.linspace(1, 0, nr)
    return x


def write_wav(path, x):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    data = (np.clip(x, -1, 1) * 32767).astype("<i2")
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(data.tobytes())


def write_mp3(path, x):
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        sys.exit("ffmpeg bulunamadı (müzik MP3'e çevrilemez)")
    with tempfile.TemporaryDirectory() as tmp:
        wav = os.path.join(tmp, "m.wav")
        write_wav(wav, x)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        subprocess.run([ffmpeg, "-y", "-loglevel", "error", "-i", wav, "-codec:a", "libmp3lame",
                        "-b:a", "112k", path], check=True)


def midi(m):
    return 440.0 * 2 ** ((m - 69) / 12.0)


NOTE = {"C": 0, "C#": 1, "Db": 1, "D": 2, "D#": 3, "Eb": 3, "E": 4, "F": 5, "F#": 6, "Gb": 6,
        "G": 7, "G#": 8, "Ab": 8, "A": 9, "A#": 10, "Bb": 10, "B": 11}


def nm(name):
    """"A3" → MIDI"""
    i = 2 if len(name) > 2 and name[1] in "#b" else 1
    return NOTE[name[:i]] + 12 * (int(name[i:]) + 1)


# ══════════════════════════════════════════════════════════════════════════════
#  Ses efektleri
# ══════════════════════════════════════════════════════════════════════════════
def sfx_all():
    rng = np.random.default_rng(7)
    out = {}

    # Zıplama: yukarı süzülen yumuşak kare + hafif hava
    n = n_of(0.16)
    f = np.linspace(260, 720, n)
    x = osc(f, 0.16, "square") * 0.35 + osc(f * 2, 0.16, "sine") * 0.15
    x = lowpass(x, 3500) * decay(n, 0.07) + lowpass(noise(n, rng), 2500) * decay(n, 0.03) * 0.15
    out["jump"] = fade(x)

    # İniş: boğuk tok ses
    n = n_of(0.18)
    f = np.linspace(110, 45, n)
    x = osc(f, 0.18) * decay(n, 0.06) + lowpass(noise(n, rng), 600) * decay(n, 0.04) * 0.8
    out["land"] = fade(x)

    # Atılma: rüzgâr süpürmesi + yükselen ton
    n = n_of(0.3)
    nz = noise(n, rng)
    sweep = np.linspace(0, 1, n)
    x = bandpass(nz, 1800, 1.2) * np.sin(np.pi * np.minimum(1, sweep * 1.4)) ** 2 * 1.4
    x += osc(np.linspace(300, 900, n), 0.3, "sine") * decay(n, 0.08) * 0.35
    out["dash"] = fade(x)

    # Hasar: aşağı inen kırık ton + çatırtı
    n = n_of(0.32)
    x = osc(np.linspace(520, 160, n), 0.32, "square") * decay(n, 0.1) * 0.5
    x += lowpass(noise(n, rng), 3000) * decay(n, 0.05) * 0.6
    out["hurt"] = fade(lowpass(x, 4000))

    # Sönme: uzun, titreyen iniş
    n = n_of(1.2)
    trem = 0.7 + 0.3 * np.sin(2 * np.pi * 9 * np.arange(n) / SR)
    x = osc(np.geomspace(440, 70, n), 1.2, "tri") * decay(n, 0.45) * trem * 0.6
    x += lowpass(noise(n, rng), 900) * decay(n, 0.3) * 0.3
    out["die"] = fade(reverb(x, 0.8, 0.4))

    # Kıvılcım: parlak çan
    n = n_of(0.45)
    base = 1320 * (1 + rng.uniform(-0.02, 0.02))
    x = (osc(base, 0.45) * decay(n, 0.12) + osc(base * 1.5, 0.45) * decay(n, 0.08) * 0.5
         + osc(base * 2.0, 0.45) * decay(n, 0.05) * 0.3)
    out["spark"] = fade(reverb(x * 0.6, 0.6, 0.25))

    # Kor (iyileşme): yükselen arpej
    parts = []
    for i, m in enumerate([nm("C5"), nm("E5"), nm("G5"), nm("C6")]):
        nn = n_of(0.5)
        tone = (osc(midi(m), 0.5) * 0.6 + osc(midi(m) * 2, 0.5) * 0.2) * decay(nn, 0.18)
        pad = np.zeros(n_of(0.09 * i))
        parts.append(np.concatenate([pad, tone, np.zeros(n_of(0.3))]))
    L = max(len(p) for p in parts)
    x = sum(np.pad(p, (0, L - len(p))) for p in parts)
    out["heal"] = fade(reverb(x * 0.5, 0.75, 0.35))

    # Meşale: "vuff" + çıtırtı
    n = n_of(0.8)
    nz = noise(n, rng)
    body = lowpass(nz, 900) * env_adsr(n, 0.04, 0.2, 0.25, 0.5) * 1.6
    crack = np.zeros(n)
    for t in rng.uniform(0.05, 0.75, 14):
        i = n_of(t)
        k = n_of(0.01)
        crack[i:i + k] += rng.uniform(0.3, 0.8) * decay(min(k, n - i), 0.002)
    x = body + highpass(crack, 1500) * 0.8
    out["torch"] = fade(x)

    # Gölge dağılması: ürkütücü inen halka modülasyonu
    n = n_of(0.7)
    carrier = osc(np.geomspace(900, 120, n), 0.7, "sine")
    mod = osc(57, 0.7, "sine")
    x = carrier * mod * decay(n, 0.25) * 0.7 + bandpass(noise(n, rng), 600, 1.5) * decay(n, 0.2) * 0.5
    out["shade_die"] = fade(reverb(x, 0.7, 0.35))

    # Ezme: kıtır tok ses
    n = n_of(0.22)
    x = osc(np.linspace(160, 60, n), 0.22) * decay(n, 0.06) * 0.9
    x += bandpass(noise(n, rng), 1200, 1.0) * decay(n, 0.04) * 0.7
    out["stomp"] = fade(x)

    # Yay: "boing"
    n = n_of(0.45)
    t = np.arange(n) / SR
    f = 220 + 420 * (1 - np.exp(-t * 18)) + 25 * np.sin(2 * np.pi * 22 * t) * np.exp(-t * 6)
    x = osc(f, 0.45, "tri") * decay(n, 0.15) * 0.7
    out["spring"] = fade(lowpass(x, 3500))

    # Çatırdama: taş çöküyor
    n = n_of(0.5)
    x = lowpass(noise(n, rng), 1400) * env_adsr(n, 0.01, 0.1, 0.5, 0.35)
    grit = np.zeros(n)
    for t in rng.uniform(0, 0.45, 25):
        i = n_of(t)
        k = n_of(0.006)
        grit[i:i + k] += rng.uniform(0.2, 0.6)
    out["crumble"] = fade(highpass(x * 0.8 + bandpass(grit, 2500, 1.5) * 0.6, 60))

    # Plaka: tık + tok (iner) / hafif tık (kalkar)
    n = n_of(0.25)
    x = osc(np.linspace(240, 110, n), 0.25) * decay(n, 0.05)
    click = np.zeros(n)
    click[:n_of(0.004)] = 1.0
    out["plate_down"] = fade(x * 0.8 + highpass(click, 2000) * 0.6)
    n = n_of(0.12)
    click = np.zeros(n)
    click[:n_of(0.003)] = 1.0
    out["plate_up"] = fade(highpass(click, 1500) * 0.7 + osc(420, 0.12) * decay(n, 0.03) * 0.3)

    # Kapı: taş sürtünmesi
    n = n_of(1.0)
    brown = np.cumsum(noise(n, rng))
    brown -= np.convolve(brown, np.ones(2000) / 2000, mode="same")
    x = lowpass(brown, 500) * env_adsr(n, 0.1, 0.2, 0.8, 0.3)
    x = normalize(x, 0.7) + osc(55, 1.0) * env_adsr(n, 0.1, 0.2, 0.6, 0.3) * 0.3
    out["door"] = fade(x)

    # Gürleme: yükselen lav
    n = n_of(1.8)
    brown = np.cumsum(noise(n, rng))
    brown -= np.convolve(brown, np.ones(4000) / 4000, mode="same")
    x = normalize(lowpass(brown, 180), 0.8) * env_adsr(n, 0.3, 0.3, 0.8, 0.9)
    x += osc(38, 1.8) * env_adsr(n, 0.3, 0.3, 0.6, 0.9) * 0.4
    out["rumble"] = fade(x)

    # Işık Taşı dolumu: yükselen pırıltı
    n = n_of(1.3)
    t = np.arange(n) / SR
    x = np.zeros(n)
    for k, ratio in enumerate([1.0, 1.5, 2.0, 2.5, 3.0]):
        f = 220 * ratio * (1 + t * 0.9)
        x += osc(f, 1.3) * (0.4 / (k + 1))
    x *= env_adsr(n, 1.1, 0.05, 1.0, 0.15)
    x += highpass(noise(n, rng), 6000) * env_adsr(n, 1.1, 0.05, 1.0, 0.15) * 0.15
    out["beacon_charge"] = fade(reverb(x, 0.8, 0.4))

    # Işık Taşı patlaması: tok vuruş + parlayan akor
    n = n_of(3.0)
    boom = osc(np.geomspace(120, 35, n), 3.0) * decay(n, 0.35) * 1.2
    boom += lowpass(noise(n, rng), 800) * decay(n, 0.15) * 0.8
    chord = np.zeros(n)
    for m in [nm("C4"), nm("G4"), nm("C5"), nm("E5"), nm("G5")]:
        chord += (osc(midi(m), 3.0) + 0.3 * osc(midi(m) * 2, 3.0)) * env_adsr(n, 0.05, 0.6, 0.5, 2.2)
    out["beacon"] = fade(reverb(boom + chord * 0.18, 0.88, 0.45))

    # Arayüz
    n = n_of(0.16)
    x = osc(660, 0.08) * decay(n_of(0.08), 0.03)
    x = np.concatenate([x, osc(990, 0.08) * decay(n_of(0.08), 0.04)])
    out["ui_accept"] = fade(reverb(x * 0.6, 0.5, 0.2))
    n = n_of(0.06)
    out["ui_move"] = fade(osc(880, 0.06, "tri") * decay(n, 0.015) * 0.5)

    for name, x in out.items():
        write_wav(os.path.join(ROOT, "sfx", f"{name}.wav"), normalize(x, 0.85))
    return list(out)


# ══════════════════════════════════════════════════════════════════════════════
#  Müzik
# ══════════════════════════════════════════════════════════════════════════════
class Track:
    def __init__(self, seconds, tail=7.0):
        self.length = n_of(seconds)
        self.buf = np.zeros(self.length + n_of(tail))

    def add(self, at, x, gain=1.0):
        i = n_of(at)
        if i >= len(self.buf):
            return
        e = min(len(self.buf), i + len(x))
        self.buf[i:e] += x[:e - i] * gain

    def render(self, room=0.86, wet=0.4, damp=4500.0, peak=0.8):
        y = reverb(self.buf, room, wet, damp)
        out = y[:self.length].copy()
        tail = y[self.length:]
        out[:len(tail)] += tail          # döngü: kuyruk başa sarılır
        # MP3'ün kendi başlangıç boşluğu döngüde tık yapmasın: uçlar yumuşar.
        return fade(normalize(out, peak), 0.02, 0.02)


def pad(freq, sec, bright=1400.0, attack=1.2, release=1.8, voices=3):
    n = n_of(sec)
    x = np.zeros(n)
    for v in range(voices):
        det = 1 + (v - (voices - 1) / 2) * 0.006
        x += osc(freq * det, sec, "saw", phase=v * 1.3)
    x = lowpass(x / voices, bright, 2)
    return x * env_adsr(n, attack, 0.5, 0.85, release)


def choir(freq, sec, vowel=(700, 1150)):
    n = n_of(sec)
    t = np.arange(n) / SR
    vib = 1 + 0.004 * np.sin(2 * np.pi * 5.2 * t)
    src = sum(osc(freq * k * vib, sec, "saw") / k for k in (1,)) + 0.4 * osc(freq * 2.003 * vib, sec, "saw")
    x = bandpass(src, vowel[0], 3) + 0.6 * bandpass(src, vowel[1], 4)
    return x * env_adsr(n, 1.5, 0.5, 0.9, 2.0)


def pluck(freq, sec=1.6, bright=1.0):
    n = n_of(sec)
    x = np.zeros(n)
    for k in range(1, 7):
        x += osc(freq * k, sec) * decay(n, 0.9 / (k ** (1.2 / bright))) / k
    x[:n_of(0.004)] *= np.linspace(0, 1, n_of(0.004))
    return x


def bell(freq, sec=2.5):
    n = n_of(sec)
    x = np.zeros(n)
    for ratio, amp, tau in ((1.0, 1.0, 1.2), (2.76, 0.5, 0.5), (5.4, 0.25, 0.25), (8.93, 0.12, 0.12)):
        x += osc(freq * ratio, sec) * decay(n, tau) * amp
    return x


def bass(freq, sec, drive=1.5):
    n = n_of(sec)
    x = np.tanh(drive * (osc(freq, sec) + 0.3 * osc(freq * 2, sec)))
    return x * env_adsr(n, 0.01, 0.1, 0.7, 0.08)


def drum(sec=0.6, f0=120, f1=50, rng=None):
    n = n_of(sec)
    x = osc(np.geomspace(f0, f1, n), sec) * decay(n, 0.12)
    if rng is not None:
        x += lowpass(noise(n, rng), 1500) * decay(n, 0.02) * 0.4
    return x


def wind(sec, rng, fc=500):
    n = n_of(sec)
    lfo = 0.55 + 0.45 * np.sin(2 * np.pi * np.arange(n) / SR / 9.0)
    return bandpass(noise(n, rng), fc, 0.8) * lfo


def chord_tones(root, quality):
    return [root, root + (3 if quality == "m" else 4), root + 7]


def music_menu():
    rng = np.random.default_rng(1)
    bpm = 66
    bar = 4 * 60 / bpm
    prog = [("A2", "m"), ("F2", "M"), ("C3", "M"), ("G2", "M")] * 4
    T = Track(bar * len(prog))
    for i, (r, q) in enumerate(prog):
        root = nm(r)
        for m in chord_tones(root + 12, q):
            T.add(i * bar, pad(midi(m), bar + 1.5, 1100), 0.22)
        T.add(i * bar, pad(midi(root), bar + 1.5, 600, voices=2), 0.25)
    melody = ["E5", "", "D5", "C5", "", "C5", "", "", "A4", "", "C5", "D5", "E5", "", "G5", "E5",
              "E5", "", "D5", "C5", "", "A4", "", "", "C5", "", "B4", "G4", "A4", "", "", ""]
    step = bar / 4
    for rep, octave in ((0, 1.0), (8, 1.0)):
        for i, note in enumerate(melody):
            if note:
                T.add(rep * bar + i * step, bell(midi(nm(note)) * octave, 2.6), 0.16)
                if rep and i % 3 == 0:
                    T.add(rep * bar + i * step + step * 2, bell(midi(nm(note)) * 0.5, 2.0), 0.08)
    T.add(0, wind(bar * len(prog), rng, 400), 0.05)
    return T.render(0.88, 0.45)


def music_cave():
    rng = np.random.default_rng(2)
    sec = 64.0
    T = Track(sec)
    for start in np.arange(0, sec, 16.0):
        T.add(start, pad(midi(nm("D2")), 17.5, 500, attack=4, release=5, voices=2), 0.3)
        T.add(start, pad(midi(nm("A2")), 17.5, 600, attack=5, release=5, voices=2), 0.18)
    T.add(32, pad(midi(nm("F3")), 17, 700, attack=6, release=6), 0.12)
    scale = [nm(n) for n in ("D4", "F4", "G4", "A4", "C5", "D5", "F5")]
    t = 1.0
    while t < sec - 2:
        m = scale[rng.integers(0, len(scale))]
        T.add(t, pluck(midi(m), 2.0, 0.8), 0.22)
        if rng.random() < 0.3:
            T.add(t + 0.5, pluck(midi(m + 7), 1.6, 0.8), 0.12)
        t += rng.choice([1.5, 2.0, 2.5, 3.0, 4.0])
    for d in rng.uniform(0, sec, 26):
        f = rng.uniform(1800, 3200)
        T.add(d, osc(np.linspace(f, f * 0.7, n_of(0.12)), 0.12) * decay(n_of(0.12), 0.03), 0.06)
    T.add(0, wind(sec, rng, 350), 0.08)
    return T.render(0.9, 0.5, 3500)


def music_temple():
    rng = np.random.default_rng(3)
    sec = 64.0
    T = Track(sec)
    prog = ["E2", "F2", "G2", "F2"]
    for i, start in enumerate(np.arange(0, sec, 8.0)):
        r = nm(prog[i % 4])
        for m, vow in ((r + 12, (700, 1100)), (r + 19, (500, 900)), (r + 24, (400, 1700))):
            T.add(start, choir(midi(m), 9.5, vow), 0.14)
        T.add(start, pad(midi(r), 9.5, 400, voices=2), 0.2)
    phr = [nm(n) for n in ("E4", "F4", "G4", "B4", "C5", "E5")]
    for b in range(int(sec / 0.5)):
        t = b * 0.5
        if b % 8 in (0, 3, 5):
            T.add(t, pluck(midi(phr[(b * 7 + b // 8) % len(phr)]), 1.8, 1.4), 0.16)
        if b % 4 == 0:
            T.add(t, drum(0.7, 110, 55, rng), 0.35)
        if b % 8 == 6:
            T.add(t, drum(0.4, 180, 90, rng), 0.18)
    for d in rng.uniform(0, sec, 18):
        f = rng.uniform(2000, 3500)
        T.add(d, osc(np.linspace(f, f * 0.75, n_of(0.1)), 0.1) * decay(n_of(0.1), 0.025), 0.05)
    return T.render(0.9, 0.48, 4000)


def music_ember():
    rng = np.random.default_rng(4)
    bpm = 104
    beat = 60 / bpm
    bars = 24
    T = Track(bars * 4 * beat)
    riff = ["C2", "C2", "Eb2", "C2", "G1", "C2", "Bb1", "C2"]
    prog = [("C3", "m"), ("Ab2", "M"), ("Eb3", "M"), ("G2", "M")]
    for b in range(bars):
        t0 = b * 4 * beat
        r, q = prog[(b // 2) % 4]
        for m in chord_tones(nm(r), q):
            T.add(t0, pad(midi(m), 4 * beat + 0.6, 900, attack=0.4, release=0.5), 0.12)
        for i in range(8):
            base = nm(riff[i]) + (nm(r) - nm("C3") if (b // 2) % 4 else 0)
            T.add(t0 + i * beat / 2, bass(midi(base), beat / 2 * 0.9), 0.32)
        T.add(t0, drum(0.6, 90, 40, rng), 0.5)
        T.add(t0 + 2 * beat, drum(0.6, 90, 40, rng), 0.5)
        T.add(t0 + 1.5 * beat, drum(0.3, 200, 120, rng), 0.2)
        T.add(t0 + 3.5 * beat, drum(0.3, 200, 120, rng), 0.2)
        if b >= 8:
            arp = chord_tones(nm(r) + 24, q)
            for i in range(8):
                T.add(t0 + i * beat / 2, pluck(midi(arp[i % 3]), 0.6, 1.5), 0.08)
    T.add(0, wind(bars * 4 * beat, rng, 220), 0.06)
    return T.render(0.82, 0.32, 5000, peak=0.82)


def music_ending():
    rng = np.random.default_rng(5)
    bpm = 60
    bar = 4 * 60 / bpm
    prog = [("C3", "M"), ("G2", "M"), ("A2", "m"), ("F2", "M")] * 4
    T = Track(bar * len(prog))
    for i, (r, q) in enumerate(prog):
        root = nm(r)
        for m in chord_tones(root + 12, q):
            T.add(i * bar, pad(midi(m), bar + 2, 1500), 0.2)
        T.add(i * bar, pad(midi(root), bar + 2, 700, voices=2), 0.24)
    melody = ["G5", "E5", "D5", "C5", "D5", "", "B4", "G4", "A4", "C5", "E5", "", "F5", "E5", "C5", ""]
    for rep in range(4):
        for i, note in enumerate(melody):
            if note:
                T.add(rep * 4 * bar + i * bar / 4, bell(midi(nm(note)), 3.0), 0.15)
    return T.render(0.9, 0.48)


def main():
    names = sfx_all()
    print("efektler:", len(names))
    for name, fn in (("menu", music_menu), ("magara", music_cave), ("mabet", music_temple),
                     ("kor", music_ember), ("son", music_ending)):
        write_mp3(os.path.join(ROOT, "music", f"{name}.mp3"), fn())
        print("müzik:", name)


if __name__ == "__main__":
    main()
