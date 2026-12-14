#!/usr/bin/env python3
"""Synthesize Pixel Peak's retro sound effects into res/raw/*.wav.

Run from anywhere:  python3 tools/make_sounds.py
Uses only the standard library (wave/math/random). Output is 22050 Hz
mono 16-bit PCM, which SoundPool plays happily on every Android version.
Regenerating is deterministic (fixed seed).
"""

import math
import random
import struct
import wave
from pathlib import Path

SR = 22050
rng = random.Random(1234)
OUT = Path(__file__).resolve().parents[1] / "res" / "raw"


def tone(f0, f1, dur, wave_kind="sine", gain=0.6, decay=6.0):
    """Frequency sweep f0 -> f1 over dur seconds, exp-decay envelope."""
    n = max(1, int(dur * SR))
    out = []
    phase = 0.0
    for i in range(n):
        t = i / SR
        freq = f0 + (f1 - f0) * (i / n)
        phase += 2.0 * math.pi * freq / SR
        s = math.sin(phase)
        sample = (0.65 if s >= 0 else -0.65) + 0.35 * s if wave_kind == "square" else s
        attack = min(1.0, i / (0.003 * SR))
        fade_out = min(1.0, max(0.0, (n - i) / (0.004 * SR)))
        env = attack * fade_out * math.exp(-decay * t)
        out.append(sample * gain * env)
    return out


def noise_burst(dur, gain=0.9, decay=7.0, smooth=0.30):
    """Low-passed noise burst (explosion body)."""
    n = max(1, int(dur * SR))
    out = []
    state = 0.0
    for i in range(n):
        t = i / SR
        state += smooth * (rng.uniform(-1.0, 1.0) - state)
        attack = min(1.0, i / (0.002 * SR))
        fade_out = min(1.0, max(0.0, (n - i) / (0.010 * SR)))
        env = attack * fade_out * math.exp(-decay * t)
        out.append(state * 1.9 * gain * env)
    return out


def mix(tracks):
    """tracks: list of (samples, start_seconds, gain)."""
    total = 0
    for samples, start, _ in tracks:
        total = max(total, int(start * SR) + len(samples))
    out = [0.0] * total
    for samples, start, gain in tracks:
        base = int(start * SR)
        for i, s in enumerate(samples):
            out[base + i] += s * gain
    return out


def melody(notes, note_dur, step, gain=0.5, decay=3.0):
    tracks = []
    for i, freq in enumerate(notes):
        tracks.append((tone(freq, freq, note_dur, "square", gain, decay), i * step, 1.0))
        tracks.append((tone(freq, freq, note_dur, "sine", gain * 0.5, decay), i * step, 1.0))
    return mix(tracks)


def write_wav(name, samples, peak=0.75):
    m = max((abs(s) for s in samples), default=0.0)
    scale = (peak / m) if m > 0 else 0.0
    frames = b"".join(
        struct.pack("<h", max(-32767, min(32767, int(s * scale * 32767))))
        for s in samples
    )
    OUT.mkdir(parents=True, exist_ok=True)
    with wave.open(str(OUT / name), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(frames)
    print(f"{name}: {len(samples) / SR:.2f}s, {len(frames) + 44} bytes")


def main():
    # Jump: quick rising chirp.
    write_wav("jump.wav", tone(300, 720, 0.14, "square", 0.5, decay=10.0),
              peak=0.5)

    # Coin: bright two-note ding.
    write_wav("coin.wav",
              melody([988, 1319], 0.16, 0.07, gain=0.45, decay=7.0), peak=0.55)

    # Stomp: short thump + squelch.
    stomp = mix([
        (noise_burst(0.16, gain=0.8, decay=12.0, smooth=0.3), 0.0, 1.0),
        (tone(220, 60, 0.16, "sine", 0.6, decay=10.0), 0.0, 1.0),
    ])
    write_wav("stomp.wav", stomp, peak=0.7)

    # Hurt: harsh buzz + noise.
    hurt = mix([
        (noise_burst(0.30, gain=0.9, decay=8.0, smooth=0.3), 0.0, 1.0),
        (tone(180, 70, 0.30, "square", 0.45, decay=8.0), 0.0, 1.0),
    ])
    write_wav("hurt.wav", hurt, peak=0.75)

    # Level start: ascending jingle.
    write_wav("start.wav",
              melody([262, 392, 523, 659], 0.13, 0.11, gain=0.48, decay=3.5),
              peak=0.65)

    # Checkpoint: jaunty two-note flag raise.
    write_wav("checkpoint.wav",
              melody([659, 988], 0.18, 0.09, gain=0.5, decay=4.5), peak=0.6)

    # Win: little fanfare arpeggio.
    write_wav("win.wav",
              melody([523, 659, 784, 1047, 784, 1047], 0.16, 0.12,
                     gain=0.5, decay=3.0),
              peak=0.65)

    # Game over: descending jingle.
    write_wav("gameover.wav",
              melody([392, 330, 262, 196], 0.20, 0.19, gain=0.50, decay=2.5),
              peak=0.65)

    # Heart pickup: warm blooming rise.
    write_wav("heart.wav", tone(520, 880, 0.22, "sine", 0.55, decay=6.0),
              peak=0.55)

    # Gem: sparkling high arpeggio.
    write_wav("gem.wav",
              melody([1319, 1568, 2093], 0.14, 0.06, gain=0.45, decay=7.0),
              peak=0.55)


if __name__ == "__main__":
    main()
