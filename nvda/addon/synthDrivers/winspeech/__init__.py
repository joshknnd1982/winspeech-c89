# WinSpeech synthesizer driver for NVDA.
# Speech engine: portable C reimplementation of the WinSpeech 3.0N engine
# (WSPLIB20.DLL), loaded from lib/x86/winspeech.dll (32-bit NVDA) or
# lib/x64/winspeech.dll (64-bit NVDA).
# Compatible with NVDA 2023.1 (Python 3.7, 32-bit) through 2026.x (Python 3.13, 64-bit).

import ctypes
import os
import queue
import threading
import unicodedata
from collections import OrderedDict

import config
import nvwave
from logHandler import log
from synthDriverHandler import SynthDriver as BaseSynthDriver, VoiceInfo, synthIndexReached, synthDoneSpeaking
from speech.commands import (
	IndexCommand,
	CharacterModeCommand,
	BreakCommand,
	PitchCommand,
	RateCommand,
	VolumeCommand,
)

try:
	from autoSettingsUtils.driverSetting import BooleanDriverSetting
except ImportError:  # older NVDA
	from driverHandler import BooleanDriverSetting

try:
	import addonHandler
	addonHandler.initTranslation()
except Exception:
	pass
try:
	_
except NameError:
	def _(s):
		return s

# engine flags (wsp.h)
FLAG_DIGITS = 0x0001         # read numbers digit by digit
FLAG_QUIET_PUNCT = 0x0002    # do not name punctuation marks
FLAG_NO_USER_DICT = 0x0100   # skip the user dictionary and the spelling of vowel-less words
FLAG_SPELL_CAPS = 0x0200     # spell words written in capitals
TRIM_END = 0x10000           # DLL: drop trailing silence of the last piece

AUDIO_CALLBACK = ctypes.CFUNCTYPE(
	ctypes.c_int, ctypes.c_void_p, ctypes.POINTER(ctypes.c_short), ctypes.c_int, ctypes.c_int)

_dll = None


def _loadDll():
	global _dll
	if _dll is not None:
		return _dll
	arch = "x64" if ctypes.sizeof(ctypes.c_void_p) == 8 else "x86"
	path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "lib", arch, "winspeech.dll")
	dll = ctypes.CDLL(path)
	dll.wsd_version.restype = ctypes.c_int
	if dll.wsd_version() < 0x0100:
		raise RuntimeError("winspeech.dll is too old")
	dll.wsd_output_rate.restype = ctypes.c_long
	dll.wsd_open.restype = ctypes.c_void_p
	dll.wsd_open.argtypes = [ctypes.c_int]
	dll.wsd_close.restype = None
	dll.wsd_close.argtypes = [ctypes.c_void_p]
	dll.wsd_set_user_dictionary.restype = ctypes.c_int
	dll.wsd_set_user_dictionary.argtypes = [ctypes.c_void_p, ctypes.c_int]
	dll.wsd_abort.restype = None
	dll.wsd_abort.argtypes = [ctypes.c_void_p]
	dll.wsd_speak_marked.restype = ctypes.c_int
	dll.wsd_speak_marked.argtypes = [
		ctypes.c_void_p, ctypes.c_char_p, ctypes.c_long, ctypes.c_int, ctypes.c_int, ctypes.c_int,
		AUDIO_CALLBACK, ctypes.c_void_p,
		ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_int), ctypes.c_int]
	_dll = dll
	return dll


def _outputDevice():
	try:
		return config.conf["audio"]["outputDevice"]
	except KeyError:
		return config.conf["speech"]["outputDevice"]


# characters the engine cannot read, mapped to ASCII
_PUNCT_MAP = {
	"‘": "'", "’": "'", "‚": "'", "‛": "'",
	"“": '"', "”": '"', "„": '"', "″": '"',
	"–": "-", "—": " - ", "―": " - ", "−": "-",
	"…": "...", " ": " ", " ": " ", " ": " ", " ": " ",
	"¢": " cents ", "£": " pounds ", "¥": " yen ", "€": " euros ",
	"©": " copyright ", "®": " registered ", "°": " degrees ",
	"½": " one half ", "¼": " one quarter ", "¾": " three quarters ",
	"×": " times ", "÷": " divided by ", "±": " plus or minus ",
	"•": " ", "·": " ",
}


def _encodeText(text):
	"""Unicode -> ASCII bytes for the engine (accents dropped).  The engine
	reads bytes 0x80-0xff as pauses, so anything else becomes a space."""
	out = []
	for ch in text:
		if ch in _PUNCT_MAP:
			out.append(_PUNCT_MAP[ch])
			continue
		o = ord(ch)
		if o < 0x20 and ch not in "\t":
			out.append(" ")
		elif o < 0x80:
			out.append(ch)
		else:
			base = "".join(c for c in unicodedata.normalize("NFKD", ch) if ord(c) < 0x80)
			out.append(base if base.strip() else " ")
	return "".join(out).encode("ascii", "replace")


def _clamp(v, lo, hi):
	return lo if v < lo else hi if v > hi else v


def _percentToEngine(p):
	"""NVDA 0..100 -> engine 0..255 (50 -> 128, the engine default)"""
	return _clamp((int(p) * 255 + 50) // 100, 0, 255)


def _engineToPercent(v):
	return _clamp((int(v) * 100 + 127) // 255, 0, 100)


class _Segment(object):
	"""Text spoken with one set of prosody, with the indexes inside it."""
	def __init__(self, tempo, pitch, volume, flags, spell=False):
		self.tempo = tempo
		self.pitch = pitch
		self.volume = volume
		self.flags = flags
		self.spell = spell   # character mode
		self.text = b""
		self.offsets = []    # byte offsets of indexes inside the text
		self.indexes = []    # NVDA index numbers, same order
		self.trailing = []   # indexes after the last text


class _Job(object):
	"""One speak() call: ('segment', _Segment), ('index', n) and ('break', ms) items."""
	def __init__(self, items, generation, userDict):
		self.items = items
		self.generation = generation
		self.userDict = userDict


class SynthDriver(BaseSynthDriver):
	name = "winspeech"
	# Translators: name of the synthesizer in the synthesizer selection dialog
	description = _("WinSpeech")

	supportedSettings = (
		BaseSynthDriver.RateSetting(),
		BaseSynthDriver.PitchSetting(),
		BaseSynthDriver.VolumeSetting(),
		# Translators: checkbox in the voice settings panel
		BooleanDriverSetting("userDictionary", _("Use &user dictionary"), availableInSettingsRing=True, defaultVal=True),
		# Translators: checkbox in the voice settings panel
		BooleanDriverSetting("spellNoVowels", _("Spell words &without vowels"), availableInSettingsRing=True, defaultVal=True),
		# Translators: checkbox in the voice settings panel
		BooleanDriverSetting("spellCaps", _("Spell words in &capitals"), availableInSettingsRing=True, defaultVal=False),
		# Translators: checkbox in the voice settings panel
		BooleanDriverSetting("readDigits", _("Read numbers as &digits"), availableInSettingsRing=True, defaultVal=False),
		# Translators: checkbox in the voice settings panel
		BooleanDriverSetting("namePunctuation", _("Engine &names punctuation"), availableInSettingsRing=True, defaultVal=False),
	)
	supportedCommands = {
		IndexCommand,
		CharacterModeCommand,
		BreakCommand,
		PitchCommand,
		RateCommand,
		VolumeCommand,
	}
	supportedNotifications = {synthIndexReached, synthDoneSpeaking}

	@classmethod
	def check(cls):
		try:
			_loadDll()
			return True
		except Exception:
			log.debugWarning("WinSpeech engine DLL could not be loaded", exc_info=True)
			return False

	def __init__(self):
		super(SynthDriver, self).__init__()
		self._dll = _loadDll()
		self._handle = self._dll.wsd_open(1)
		if not self._handle:
			raise RuntimeError("wsd_open failed")
		self._tempo = 128
		self._pitch = 128
		self._volume = 100
		self._userDict = True
		self._spellNoVowels = True
		self._spellCaps = False
		self._readDigits = False
		self._namePunctuation = False
		self._generation = 0                    # incremented by cancel()
		self._speaking = False
		self._speakingLock = threading.Lock()
		self._pending = None                    # last audio block not yet fed
		self._job = None
		self._marks = []
		self._marksDone = 0
		self._player = nvwave.WavePlayer(
			channels=1,
			samplesPerSec=int(self._dll.wsd_output_rate()),
			bitsPerSample=16,
			outputDevice=_outputDevice(),
		)
		self._queue = queue.Queue()
		self._callback = AUDIO_CALLBACK(self._onAudio)   # keep a reference
		self._thread = threading.Thread(target=self._worker, name="WinSpeech speech")
		self._thread.daemon = True
		self._thread.start()

	def terminate(self):
		self.cancel()
		self._queue.put(None)
		self._thread.join(5)
		self._player.close()
		super(SynthDriver, self).terminate()

	def __del__(self):
		try:
			if self._handle and not self._thread.is_alive():
				self._dll.wsd_close(self._handle)
				self._handle = None
		except Exception:
			pass

	def _flags(self):
		f = 0
		if self._readDigits:
			f |= FLAG_DIGITS
		if not self._namePunctuation:
			f |= FLAG_QUIET_PUNCT
		if not self._spellNoVowels:
			f |= FLAG_NO_USER_DICT
		if self._spellCaps:
			f |= FLAG_SPELL_CAPS
		return f

	# ------------------------------------------------------------------
	# speech

	def speak(self, speechSequence):
		tempo, pitch, volume = self._tempo, self._pitch, self._volume
		flags = self._flags()
		charMode = False
		items = []
		seg = None

		def closeSegment():
			if seg is not None:
				items.append(("segment", seg))
				items.extend(("index", i) for i in seg.trailing)

		for item in speechSequence:
			if isinstance(item, str):
				data = _encodeText(item)
				if not data.strip():
					continue
				if charMode:
					# capitals are spelled letter by letter (engine flag 0x200)
					data = data.upper()
				if seg is not None and seg.spell != charMode:
					closeSegment()
					seg = None
				if seg is None:
					seg = _Segment(tempo, pitch, volume, flags | (FLAG_SPELL_CAPS if charMode else 0), charMode)
				for i in seg.trailing:
					seg.offsets.append(len(seg.text))
					seg.indexes.append(i)
				seg.trailing = []
				seg.text = (seg.text + b" " + data) if seg.text else data
			elif isinstance(item, IndexCommand):
				if seg is None:
					items.append(("index", item.index))
				else:
					seg.trailing.append(item.index)
			elif isinstance(item, CharacterModeCommand):
				charMode = item.state
			elif isinstance(item, BreakCommand):
				closeSegment()
				seg = None
				items.append(("break", item.time))
			elif isinstance(item, (PitchCommand, RateCommand, VolumeCommand)):
				if isinstance(item, PitchCommand):
					new = (tempo, _percentToEngine(item.newValue), volume)
				elif isinstance(item, RateCommand):
					new = (_percentToEngine(item.newValue), pitch, volume)
				else:
					new = (tempo, pitch, _clamp(int(item.newValue), 0, 100))
				if new != (tempo, pitch, volume):
					closeSegment()
					seg = None
					tempo, pitch, volume = new
		closeSegment()
		self._queue.put(_Job(items, self._generation, self._userDict))

	def cancel(self):
		self._generation += 1
		try:
			while True:
				job = self._queue.get_nowait()
				if job is None:
					self._queue.put(None)
					break
		except queue.Empty:
			pass
		with self._speakingLock:
			if self._speaking:
				self._dll.wsd_abort(self._handle)
		self._player.stop()

	def pause(self, switch):
		self._player.pause(switch)

	# ------------------------------------------------------------------
	# worker thread

	def _cancelled(self, job):
		return job.generation != self._generation

	def _notifyIndex(self, index):
		return lambda: synthIndexReached.notify(synth=self, index=index)

	def _feedPending(self, onDone=None):
		data = self._pending
		self._pending = None
		if data is None:
			if onDone is None:
				return
			data = b"\0\0\0\0"            # two silent samples to carry the callback
		self._player.feed(data, onDone=onDone)

	def _onAudio(self, user, samples, count, mark):
		job = self._job
		if self._cancelled(job):
			return 1
		if count > 0:
			data = ctypes.string_at(samples, count * 2)
			# keep one block back, so an index can be attached to its end
			self._feedPending()
			self._pending = data
		elif 0 <= mark < len(self._marks):
			self._marksDone = mark + 1
			self._feedPending(onDone=self._notifyIndex(self._marks[mark]))
		return 1 if self._cancelled(job) else 0

	def _speakSegment(self, job, seg, last):
		n = len(seg.indexes)
		offs = (ctypes.c_int * max(n, 1))(*seg.offsets)
		vals = (ctypes.c_int * max(n, 1))(*range(n))
		self._marks = seg.indexes
		self._marksDone = 0
		with self._speakingLock:
			if self._cancelled(job):
				return
			self._speaking = True
		try:
			rc = self._dll.wsd_speak_marked(
				self._handle, seg.text, seg.flags | (TRIM_END if last else 0),
				seg.tempo, seg.pitch, seg.volume, self._callback, None, offs, vals, n)
			if rc:
				log.debugWarning("WinSpeech: engine error %d" % rc)
		finally:
			with self._speakingLock:
				self._speaking = False
		# indexes the engine never reported must still be reported, or say all stops
		if not self._cancelled(job):
			for index in self._marks[self._marksDone:]:
				self._feedPending(onDone=self._notifyIndex(index))
			self._marksDone = n

	def _worker(self):
		while True:
			job = self._queue.get()
			if job is None:
				break
			self._job = job
			self._pending = None
			try:
				if self._dll.wsd_set_user_dictionary(self._handle, 1 if job.userDict else 0):
					log.debugWarning("WinSpeech: user dictionary could not be changed")
				segments = [i for i, item in enumerate(job.items) if item[0] == "segment"]
				lastSeg = segments[-1] if segments else -1
				for k, item in enumerate(job.items):
					if self._cancelled(job):
						break
					kind = item[0]
					if kind == "segment":
						self._speakSegment(job, item[1], k == lastSeg)
					elif kind == "index":
						self._feedPending(onDone=self._notifyIndex(item[1]))
					elif kind == "break":
						self._feedPending()
						rate = int(self._dll.wsd_output_rate())
						self._pending = b"\0\0" * int(rate * item[1] / 1000)
				if not self._cancelled(job):
					self._feedPending()
					self._player.idle()
				self._pending = None
				if not self._cancelled(job):
					synthDoneSpeaking.notify(synth=self)
			except Exception:
				log.error("WinSpeech speech thread", exc_info=True)

	# ------------------------------------------------------------------
	# settings

	def _get_rate(self):
		return _engineToPercent(self._tempo)

	def _set_rate(self, value):
		self._tempo = _percentToEngine(value)

	def _get_pitch(self):
		return _engineToPercent(self._pitch)

	def _set_pitch(self, value):
		self._pitch = _percentToEngine(value)

	def _get_volume(self):
		return self._volume

	def _set_volume(self, value):
		self._volume = _clamp(int(value), 0, 100)

	def _get_userDictionary(self):
		return self._userDict

	def _set_userDictionary(self, value):
		self._userDict = bool(value)

	def _get_spellNoVowels(self):
		return self._spellNoVowels

	def _set_spellNoVowels(self, value):
		self._spellNoVowels = bool(value)

	def _get_spellCaps(self):
		return self._spellCaps

	def _set_spellCaps(self, value):
		self._spellCaps = bool(value)

	def _get_readDigits(self):
		return self._readDigits

	def _set_readDigits(self, value):
		self._readDigits = bool(value)

	def _get_namePunctuation(self):
		return self._namePunctuation

	def _set_namePunctuation(self, value):
		self._namePunctuation = bool(value)

	def _getAvailableVoices(self):
		return OrderedDict([("usenm11a", VoiceInfo("usenm11a", "US English male", "en"))])

	def _get_voice(self):
		return "usenm11a"

	def _set_voice(self, value):
		pass
