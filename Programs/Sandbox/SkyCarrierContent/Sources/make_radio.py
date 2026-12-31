#!/usr/bin/env python3
"""Makes the radio of the sky carrier demo: Radio/CarrierRadio.flac and Programs/Sandbox/Private/SkyCarrierRadioLines.h.

The voices come from a speech model that runs on this computer (Kokoro-82M, Apache-2.0). A radio channel, the chatter of
other flights and a distant battle are made here. The track is as long as one lap of the tour and starts with it. The
header holds the time and the words of each line for the captions.

Usage:   python make_radio.py --model=<folder>     (needs kokoro-onnx, numpy, scipy, soundfile; ROCKS_CLANG_FORMAT names
the project's clang-format). The folder holds kokoro-v1.0.onnx and voices-v1.0.bin:
https://github.com/thewh1teagle/kokoro-onnx/releases/tag/model-files-v1.0. Radio/Lines keeps the voices: only new or
changed lines are spoken again, and without them the model is not needed.
"""
import os
import pathlib
import subprocess
import sys
import zlib

import numpy as np
import soundfile as sf
from scipy.signal import butter, fftconvolve, resample_poly, sosfilt

HERE = pathlib.Path(__file__).resolve().parent
RATE = 48000
LAP = 248.2650                                                       # one lap of the deck clock (SkyCarrierDeckLapSeconds)
BATTLE_END = 162.0                                                   # the tunnel and the rings belong to the music
MAX_LETTERS = 72                                                     # SkyCarrierHudLine::MaxLetters
VOICE, CHATTER, BATTLE = 1.05, 2.2, 1.7

# speaker: voice, speed, pitch, overdrive, noise
CAST = {
    "CITADEL ACTUAL": ("bm_george", 1.08, 0.97, 2.2, 0.010),
    "CITADEL": ("af_bella", 1.20, 1.00, 2.4, 0.012),
    "GUNNERY": ("am_onyx", 1.25, 1.03, 3.2, 0.016),
    "CORSAIR ONE": ("am_fenrir", 1.22, 1.03, 3.4, 0.020),
    "CORSAIR TWO": ("am_michael", 1.25, 1.05, 3.6, 0.022),
    "HAMMER SIX": ("am_adam", 1.18, 1.00, 3.2, 0.020),
    "ENGINEERING": ("am_eric", 1.22, 1.02, 3.0, 0.018),
}

# second of the tour, speaker, words
LINES = (
    (0.8, "CITADEL ACTUAL", "All stations, this is Citadel Actual. We are weapons free. Take us up!"),
    (6.4, "CORSAIR ONE", "All fighters, punching through! Stay on my wing!"),
    (11.6, "CITADEL", "Multiple contacts, zero four zero! They're coming in fast!"),
    (16.6, "CORSAIR TWO", "Tally ho! I've got eyes on the carrier!"),
    (21.6, "CITADEL ACTUAL", "Citadel is airborne. All batteries, stand by to engage."),
    (28.8, "GUNNERY", "Point defense is hot! All turrets, track and fire!"),
    (34.6, "CORSAIR ONE", "Splash one! Splash one! Two more breaking left!"),
    (40.4, "CITADEL", "Incoming, port side! Brace! Brace! Brace!"),
    (46.0, "CORSAIR TWO", "They're all over us! I need cover, now!"),
    (53.0, "ENGINEERING", "Bridge, fan three is running hot, but she's holding!"),
    (59.4, "CITADEL ACTUAL", "Keep us in the air, chief. Whatever it takes."),
    (65.0, "ENGINEERING", "Copy that! Giving you everything we've got!"),
    (71.2, "CITADEL", "Clear the deck! Ready birds, launch when able!"),
    (77.6, "CORSAIR TWO", "I'm hit! I'm hit! Losing hydraulics!"),
    (82.0, "CORSAIR ONE", "Hold it together, Two! I'm coming to you!"),
    (87.6, "CITADEL", "Two friendlies, low over the deck! Heads down!"),
    (95.0, "CORSAIR ONE", "Form up on the carrier. Nobody gets past us!"),
    (101.4, "CITADEL", "Second wave inbound! I count twenty, maybe more!"),
    (106.2, "CITADEL ACTUAL", "Then we take the fight to them. Launch Hammer."),
    (111.0, "HAMMER SIX", "Hammer Six. Ramp is up, wings are spread. Ready to go!"),
    (117.4, "CITADEL", "Hammer Six, you are cleared for launch. Good hunting!"),
    (123.0, "HAMMER SIX", "Gear up! Hammer Six is away!"),
    (130.4, "HAMMER SIX", "Clear of the deck. Climbing out over the clouds."),
    (141.4, "CITADEL", "Hammer Six, bandits on your tail! Break right! Break right!"),
    (146.6, "HAMMER SIX", "I see them! Hang on back there!"),
    (151.4, "CORSAIR ONE", "Guns, guns, guns! Got him! You're clear, Hammer!"),
    (156.8, "HAMMER SIX", "I owe you one, Corsair!"),
    (162.3, "CITADEL ACTUAL", "Corsair One, that tunnel is your way in. Full throttle!"),
    (168.4, "CORSAIR ONE", "Throttle's wide open! Hang on, Two!"),
    (173.0, "CORSAIR TWO", "This is insane! I can't even see the walls!"),
    (178.4, "CORSAIR ONE", "It's getting tight in here! Hold your line!"),
    (183.6, "CITADEL", "Five hundred knots and climbing. Watch that next bend!"),
    (189.2, "CORSAIR TWO", "Don't you dare slow down!"),
    (194.2, "CORSAIR ONE", "Last stretch! Stay on me!"),
    (204.6, "CORSAIR ONE", "I see daylight! We're through!"),
    (210.7, "CITADEL", "Corsair One, follow the gates. Do not miss a single one!"),
    (224.1, "CORSAIR TWO", "Look at him go!"),
    (238.9, "CITADEL", "That's all of them! The way is open!"),
    (241.8, "CORSAIR ONE", "Burners lit. See you on the other side."),
)


def band(x, low, high, order=2):
    return sosfilt(butter(order, [low, high], "bandpass", fs=RATE, output="sos"), x)


def compress(x, target=0.16, attack=0.004, release=0.09):
    """Brings the quiet syllables up to the loud ones."""
    fast, slow = np.exp(-1 / (attack * RATE)), np.exp(-1 / (release * RATE))
    envelope, level = np.empty_like(x), 0.0
    for index, sample in enumerate(np.abs(x)):
        keep = fast if sample > level else slow
        level = keep * level + (1 - keep) * sample
        envelope[index] = level
    return x * np.minimum(target / np.maximum(envelope, 1e-4), 6.0)


def channel(voice, rng, drive, noise):
    """The squelch opens, the voice comes through a narrow and overdriven channel, the squelch closes."""
    x = np.concatenate([np.zeros(int(.09 * RATE)), voice, np.zeros(int(.16 * RATE))])
    count = len(x)
    at = np.arange(count) / RATE
    x = band(x, 330, 3300, 4)
    x = np.tanh(compress(x / max(np.abs(x).max(), 1e-6)) * drive * 2.0)
    steps = np.arange(0, at[-1] + .2, .11)                           # the signal fades in and out
    fade = 1 - 0.35 * np.clip(np.interp(at, steps, rng.normal(0, 1, len(steps))), 0, 1.6) / 1.6
    hiss = band(rng.normal(0, 1, count), 500, 4200) * noise * (1 + 1.6 * (1 - fade)) * 6
    crackle = np.zeros(count)
    hits = rng.integers(0, count, max(2, int(at[-1] * 7)))
    crackle[hits] = rng.normal(0, 1, len(hits)) * 0.9
    y = band(np.tanh((x * fade * 0.55 + hiss + band(crackle, 900, 3600)) * 1.4), 300, 3600)
    for start, seconds, gain in ((0, .028, .55), (count - int(.075 * RATE), .07, .42)):
        length = min(int(seconds * RATE), count - start)
        y[start:start + length] += band(rng.normal(0, 1, length), 700, 3800) * np.linspace(1, .25, length) * gain
    edge = int(.004 * RATE)
    y[:edge] *= np.linspace(0, 1, edge)
    y[-edge:] *= np.linspace(1, 0, edge)
    return y / np.abs(y).max() * 0.7


def spoken(model):
    """The lines through the radio, one array each."""
    folder = HERE / "Radio/Lines"
    folder.mkdir(parents=True, exist_ok=True)
    engine, made = None, []
    for _, speaker, words in LINES:
        cast = CAST[speaker]
        path = folder / f"{zlib.crc32(repr((cast, words)).encode()):08x}.wav"
        if not path.exists():
            if engine is None:
                if not model:
                    sys.exit(f"make_radio.py: '{words}' is not spoken yet, name the model with --model=<folder>")
                from kokoro_onnx import Kokoro
                engine = Kokoro(str(model / "kokoro-v1.0.onnx"), str(model / "voices-v1.0.bin"))
            voice, speed, pitch, drive, noise = cast
            x, rate = engine.create(words, voice=voice, speed=speed / pitch, lang="en-gb" if voice[0] == "b" else "en-us")
            down = int(round(rate * pitch))
            common = np.gcd(RATE, down)
            x = resample_poly(x, RATE // common, down // common)
            loud = np.flatnonzero(np.abs(x) > .01)
            x = x[max(loud[0] - 480, 0):loud[-1] + 1440].astype(np.float64)
            y = channel(x, np.random.default_rng(zlib.crc32(words.encode())), drive, noise)
            sf.write(path, y.astype(np.float32), RATE, subtype="PCM_16")
        made.append(sf.read(path)[0])
    return made


def put(track, x, at, gain, pan=0.0):
    start = int(at * RATE)
    count = min(len(x), len(track) - start)
    if count > 0:
        track[start:start + count, 0] += x[:count] * gain * np.cos((pan + 1) * np.pi / 4)
        track[start:start + count, 1] += x[:count] * gain * np.sin((pan + 1) * np.pi / 4)


def chatter(track, voices, rng):
    """Other flights, too faint to follow: pieces of the same voices, thinner and off to the sides."""
    at = 2.0
    while at < BATTLE_END:
        x = voices[rng.integers(len(voices))]
        start = rng.integers(0, max(1, len(x) // 3))
        end = min(len(x), start + int(rng.uniform(.8, 2.0) * RATE))
        y = band(x[start:end], 550, 2100) * np.hanning(end - start) ** .15
        put(track, y, at, CHATTER * rng.uniform(.07, .13), rng.uniform(-.8, .8))
        at += rng.uniform(.9, 2.4)


def battle(track, rng):
    """Flak and guns far away, thickest while the turrets are on screen."""
    count = int(2.2 * RATE)
    echo = rng.normal(0, 1, count) * np.exp(-np.arange(count) / RATE / .55)
    echo /= np.sqrt((echo ** 2).sum())

    def far(x, wet, dry):
        y = fftconvolve(x, echo) * wet
        y[:len(x)] += x * dry
        return y / np.abs(y).max()

    def boom():
        s = np.arange(int(1.6 * RATE)) / RATE
        x = band(rng.normal(0, 1, len(s)) * np.exp(-s / rng.uniform(.12, .3)), 35, rng.uniform(160, 420))
        return far(x + .6 * np.sin(2 * np.pi * (48 * s - 14 * s * s)) * np.exp(-s / .22) * np.abs(x).max(), 1.2, .5)

    def burst():
        rate, shots = rng.uniform(9, 17), int(rng.integers(5, 14))
        x = np.zeros(int((shots / rate + .3) * RATE))
        for shot in range(shots):
            start = int(shot / rate * RATE)
            length = min(len(x) - start, int(.09 * RATE))
            x[start:start + length] += rng.normal(0, 1, length) * np.exp(-np.arange(length) / RATE / .018)
        return far(band(x, 90, 1100), .8, .6)

    at = 5.0
    while at < BATTLE_END:
        hot = 28 <= at < 52 or 70 <= at < 108 or 140 <= at < 160
        gain = BATTLE * (1.0 if hot else .55)
        if rng.random() < .45:
            put(track, burst(), at, .22 * gain * rng.uniform(.5, 1), rng.uniform(-.9, .9))
        else:
            put(track, boom(), at, .42 * gain * rng.uniform(.45, 1), rng.uniform(-.9, .9))
        at += rng.uniform(.5, 1.7) if hot else rng.uniform(1.4, 3.6)


def main():
    model = next((pathlib.Path(a.removeprefix("--model=")) for a in sys.argv[1:] if a.startswith("--model=")), None)
    voices = spoken(model)
    rng = np.random.default_rng(7)
    track = np.zeros((int(LAP * RATE), 2))
    rows = []
    for index, ((at, speaker, words), x) in enumerate(zip(LINES, voices)):
        end = at + len(x) / RATE
        if end > (LINES[index + 1][0] if index + 1 < len(LINES) else LAP) or len(words) > MAX_LETTERS:
            sys.exit(f"make_radio.py: '{words}' does not fit")
        put(track, x, at, VOICE)
        rows.append(f'{{{at:.1f}, {len(x) / RATE:.2f}, "{speaker}", "{words}"}}')
    chatter(track, voices, rng)
    battle(track, rng)
    peak = np.abs(track).max() / 0.95                                # the player gives this back
    sf.write(HERE / "Radio/CarrierRadio.flac", (track / peak).astype(np.float32), RATE, subtype="PCM_16")
    out = HERE.parents[1] / "Private/SkyCarrierRadioLines.h"
    out.write_text("\n".join([
        "#pragma once", "", "// Generated by SkyCarrierContent/Sources/make_radio.py. Do not edit.", "", "namespace sandbox {", "",
        "// One line on the radio: when it starts in the lap of the tour, how long it sounds, who speaks and the words.",
        "struct SkyCarrierRadioLine { double second; double seconds; const char* speaker; const char* words; };", "",
        "// Volume that plays S_CarrierRadio as loud as it was mixed.",
        f"inline constexpr float SkyCarrierRadioVolume = {peak:.4f}f;", "",
        "inline constexpr SkyCarrierRadioLine SkyCarrierRadioLines[] = {" + ", ".join(rows) + "};", "",
        "} // namespace sandbox", ""]), encoding="utf-8", newline="\n")
    subprocess.run([os.environ["ROCKS_CLANG_FORMAT"], "-i", str(out)], check=True)
    print(f"make_radio.py: {len(rows)} lines, {LAP} s, peak {peak:.3f}")


if __name__ == "__main__":
    main()
