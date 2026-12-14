import os, sys, time, random
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, "fakenvda"), os.path.join(HERE, "build")]
import synthDriverHandler as sdh
from speech.commands import IndexCommand
import winspeech
idx = []; done = []
sdh.synthIndexReached.register(lambda synth, index: idx.append(index))
sdh.synthDoneSpeaking.register(lambda synth: done.append(1))
s = winspeech.SynthDriver()
random.seed(3)
for i in range(300):
    s.speak(["Line number %d of the stress test." % i, IndexCommand(i)])
    time.sleep(random.random() * 0.01)
    if random.random() < 0.6: s.cancel()
    if random.random() < 0.2: s.rate = random.randrange(101); s.pitch = random.randrange(101)
    if random.random() < 0.1: s.userDictionary = not s.userDictionary
s.speak(["final", IndexCommand(999)])
t = time.time()
while 999 not in idx and time.time() - t < 20: time.sleep(0.05)
time.sleep(0.2)
print("indexes", len(idx), "done", len(done), "last", idx[-1]); assert idx[-1] == 999 and idx == sorted(idx)
s.terminate(); print("stress OK")
