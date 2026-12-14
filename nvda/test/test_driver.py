import os, sys, time, threading, ctypes
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, "fakenvda"), os.path.join(HERE, "build")]
import nvwave, synthDriverHandler as sdh
from speech.commands import *
import winspeech as ws

events = []
def _idx(synth, index):
    events.append(("index", index)); nvwave.LOG.append(("index", len(synth._player.audio)))
sdh.synthIndexReached.register(_idx)
done = threading.Event()
sdh.synthDoneSpeaking.register(lambda synth: (events.append(("done",)), done.set()))

def reset(s):
    events.clear(); done.clear(); nvwave.LOG.clear(); s._player.audio = bytearray()

def run(s, seq, timeout=30):
    reset(s); s.speak(seq); ok = done.wait(timeout); assert ok, "no synthDoneSpeaking"
    return bytes(s._player.audio)

assert ws.SynthDriver.check()
dll = ws._loadDll()
OUT_RATE = dll.wsd_output_rate()

# ---------------------------------------------------------------------------
# references

lib = ctypes.CDLL(dll._name)   # the test build exports the library itself too
lib.wsp_create.restype = ctypes.c_void_p
lib.wsp_create_bare.restype = ctypes.c_void_p
lib.wsp_set_tempo.argtypes = [ctypes.c_void_p, ctypes.c_int]
lib.wsp_set_pitch.argtypes = [ctypes.c_void_p, ctypes.c_int]
lib.wsp_get_sample_rate.restype = ctypes.c_long
lib.wsp_get_sample_rate.argtypes = [ctypes.c_void_p]
lib.wsp_text_to_pcm.restype = ctypes.c_long
lib.wsp_text_to_pcm.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint,
                                ctypes.POINTER(ctypes.POINTER(ctypes.c_ubyte)), ctypes.c_void_p]
lib.wsp_text_to_pcm_marked.restype = ctypes.c_long
lib.wsp_text_to_pcm_marked.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint,
    ctypes.POINTER(ctypes.POINTER(ctypes.c_ubyte)), ctypes.c_void_p,
    ctypes.POINTER(ctypes.c_long), ctypes.POINTER(ctypes.c_long), ctypes.c_int, ctypes.POINTER(ctypes.c_int)]
lib.wsp_free.argtypes = [ctypes.c_void_p]
ENG = lib.wsp_create()

def engine_pcm(text, flags=2, tempo=128):
    """8-bit output of the engine (= the original Text2Buf) for one call"""
    lib.wsp_set_tempo(ENG, tempo)
    p = ctypes.POINTER(ctypes.c_ubyte)()
    n = lib.wsp_text_to_pcm(ENG, text.encode(), flags, ctypes.byref(p), None)
    r = ctypes.string_at(p, n); lib.wsp_free(p); return r

def resample(pcm, pitch=128, volume=100):
    """Python model of the DLL's resampler (same integer arithmetic)"""
    lib.wsp_set_pitch(ENG, pitch); rate = lib.wsp_get_sample_rate(ENG)
    step = rate * 65536 // OUT_RATE; acc = 65536; prev = 0; out = []
    x = [b - 128 for b in pcm]; n = len(x)
    while (acc >> 16) + 1 <= n:
        i = acc >> 16; f = acc & 0xffff
        y0 = prev if i == 0 else x[i - 1]; d = x[i] - y0
        v = y0 * 65536 + d * f; v = ((v + 128 * 65536) >> 8) - 32768
        v = int(v * volume / 100) if v >= 0 else -int(-v * volume / 100)
        out.append(v)
        acc += step
    import struct
    return struct.pack("<%dh" % len(out), *out)

def dll_speak(text, flags=2 | ws.TRIM_END, tempo=128, pitch=128, volume=100, marks=()):
    h = dll.wsd_open(1); buf = []; got = []
    def cb(u, smp, n, m):
        if n: buf.append(ctypes.string_at(smp, n * 2))
        else: got.append((m, sum(len(b) for b in buf) // 2))
        return 0
    c = ws.AUDIO_CALLBACK(cb)
    offs = (ctypes.c_int * max(len(marks), 1))(*marks)
    vals = (ctypes.c_int * max(len(marks), 1))(*range(len(marks)))
    rc = dll.wsd_speak_marked(h, text.encode(), flags, tempo, pitch, volume, c, None, offs, vals, len(marks))
    dll.wsd_close(h); assert rc == 0, rc
    return b"".join(buf), got

def trim(pcm):
    return pcm.rstrip(b"\x80")

# ---------------------------------------------------------------------------
# 1. the DLL's audio is the engine's (original) output, only resampled

for text in ["Hello world, this is a test.", "Is it 21st or 22nd?", "I paid $12.50 for 3 apples!"]:
    for pitch, vol in ((128, 100), (0, 100), (255, 37)):
        a, _ = dll_speak(text, pitch=pitch, volume=vol)
        assert a == resample(trim(engine_pcm(text)), pitch, vol), (text, pitch, vol)
print("DLL audio == original engine output resampled: OK")

# markers never change the audio, and arrive in order at word starts
text = "The quick brown fox jumps over the lazy dog. Is that right? Yes, it is."
plain, _ = dll_speak(text)
offs = [i + 1 for i, ch in enumerate(text) if ch == " "] + [len(text)]
marked, got = dll_speak(text, marks=offs)
assert marked == plain and [m for m, p in got] == list(range(len(offs)))
pos = [p for m, p in got]
assert pos == sorted(pos) and pos[-1] == len(plain) // 2 and pos[0] > 0
print("markers: audio unchanged, %d in order: OK" % len(got))

# long text is spoken completely, sentence by sentence (the original drops
# everything past ~600 units in one call)
para = " ".join("Sentence number %d tells a long story about the quick brown fox and the lazy dog." % i for i in range(1, 15))
a, _ = dll_speak(para)
sentences = ["Sentence number %d tells a long story about the quick brown fox and the lazy dog. " % i for i in range(1, 15)]
sentences[-1] = sentences[-1].rstrip()
ref = b"".join(engine_pcm(t) for t in sentences[:-1]) + trim(engine_pcm(sentences[-1]))
assert a == resample(ref), "chunked paragraph"
print("long paragraph: %d sentences, %.1f s, complete: OK" % (len(sentences), len(a) / 2 / OUT_RATE))
# a single sentence longer than one engine call is split, nothing is lost
huge = "and " * 400 + "the end"
a, got = dll_speak(huge, marks=[len(huge) - 7])
assert len(a) / 2 / OUT_RATE > 60 and got[0][1] < len(a) // 2
print("one 2000-character sentence: %.1f s: OK" % (len(a) / 2 / OUT_RATE))

# ---------------------------------------------------------------------------
# 2. the driver

s = ws.SynthDriver()
import speech.commands as sc; sc._Prosody.synth = s
print("defaults rate/pitch/volume:", s.rate, s.pitch, s.volume, s.userDictionary, s.spellNoVowels, s.spellCaps, s.readDigits, s.namePunctuation)
assert (s.rate, s.pitch, s.volume) == (50, 50, 100)

lines = ["Hello world, this is a test.", "The quick brown fox jumps over the lazy dog.", "I have 123 apples and $4.50."]
seq = []
for i, line in enumerate(lines):
    seq += [line, IndexCommand(i + 1)]
t0 = time.time(); audio = run(s, seq)
print("say all events:", events, "%.2fs" % (time.time() - t0))
assert events == [("index", 1), ("index", 2), ("index", 3), ("done",)], events
assert audio == dll_speak(" ".join(lines))[0], "say all audio"
pos = [v for k, v in nvwave.LOG if k == "index"]
assert pos == sorted(pos) and pos[-1] == len(audio) and pos[0] < pos[1] < pos[2]
print("say all audio identical to one utterance; index positions:", [p // 2 for p in pos])

audio = run(s, ["Start", "button", IndexCommand(4)])
assert audio == dll_speak("Start button")[0] and events == [("index", 4), ("done",)]

# index after every word
words = ("The quick brown fox jumps over the lazy dog and keeps on running far away " * 4).split()
seq = []
for i, w in enumerate(words):
    seq += [w, IndexCommand(100 + i)]
audio = run(s, seq)
idx = [e[1] for e in events if e[0] == "index"]
pos = [v for k, v in nvwave.LOG if k == "index"]
assert idx == [100 + i for i in range(len(words))] and pos == sorted(pos) and len(set(pos)) == len(pos)
assert audio == dll_speak(" ".join(words))[0]
print("index per word: %d in order, all at distinct positions: OK" % len(idx))

# cancel
reset(s)
s.speak(["This is a long sentence that will be interrupted before it ends. " * 5, IndexCommand(9)])
time.sleep(0.05); s.cancel(); time.sleep(0.5)
assert ("done",) not in events and ("index", 9) not in events
print("cancel: OK")

# commands: character mode, pitch (capitals), rate, volume, break
audio = run(s, [CharacterModeCommand(True), "abc", CharacterModeCommand(False), PitchCommand(offset=30),
                "Capital", PitchCommand(), RateCommand(offset=40), "fast", RateCommand(),
                VolumeCommand(offset=-50), "quiet", VolumeCommand(), BreakCommand(250), "end", IndexCommand(5)])
assert events == [("index", 5), ("done",)], events
spelled = dll_speak("ABC", flags=2 | 0x200, pitch=128)[0]
assert audio.startswith(spelled[:len(spelled) // 2])
cap = dll_speak("Capital", pitch=ws._percentToEngine(80))[0]
assert cap[:2000] in audio
print("commands (char mode spelled, pitch/rate/volume/break): OK")

# only an index / empty / unicode
audio = run(s, [IndexCommand(7)]); assert events == [("index", 7), ("done",)]
run(s, ["Café “quoted” — naïve 中文 ½ °", IndexCommand(1)]); assert events == [("index", 1), ("done",)]
print("index only, unicode: OK")

# settings and their effect
assert run(s, ["NVDA"]) == dll_speak("NVDA")[0]
s.spellCaps = True; assert run(s, ["NVDA"]) == dll_speak("NVDA", flags=2 | 0x200 | ws.TRIM_END)[0]; s.spellCaps = False
s.readDigits = True; assert run(s, ["1997"]) == dll_speak("1997", flags=3 | ws.TRIM_END)[0]; s.readDigits = False
s.namePunctuation = True; assert run(s, ["a/b"]) == dll_speak("a/b", flags=ws.TRIM_END)[0]; s.namePunctuation = False
s.spellNoVowels = False; assert run(s, ["xyz"]) == dll_speak("xyz", flags=2 | 0x100 | ws.TRIM_END)[0]; s.spellNoVowels = True
with_dict = run(s, ["chef"]); s.userDictionary = False; without = run(s, ["chef"]); s.userDictionary = True
assert with_dict != without and run(s, ["chef"]) == with_dict
s.rate = 100; fast = run(s, [lines[1]]); s.rate = 0; slow = run(s, [lines[1]]); s.rate = 50
assert len(slow) > len(audio) and len(fast) < len(slow)
s.pitch = 100; hi = run(s, [lines[1]]); s.pitch = 50
assert hi == dll_speak(lines[1], pitch=255)[0] and len(hi) < len(run(s, [lines[1]]))
for sid in ["rate", "pitch", "volume"]:
    for v in range(0, 101):
        setattr(s, sid, v); assert getattr(s, sid) == v, (sid, v)
for sid in ["userDictionary", "spellNoVowels", "spellCaps", "readDigits", "namePunctuation"]:
    for v in (True, False, True):
        setattr(s, sid, v); assert getattr(s, sid) is v
s.spellCaps = False; s.readDigits = False; s.namePunctuation = False; s.rate = 50; s.pitch = 50; s.volume = 100
print("settings: round trips and effects: OK")

# long say all through the driver: nothing lost, indexes in order
seq = []
for i in range(40):
    seq += ["Paragraph %d. It has several sentences, some with numbers like %d. Does it end? Yes." % (i, i * 1234), IndexCommand(i)]
audio = run(s, seq, 60)
assert [e[1] for e in events if e[0] == "index"] == list(range(40))
print("40-paragraph say all: %.1f s of audio, indexes in order: OK" % (len(audio) / 2 / OUT_RATE))
s.terminate()
print("OK")
