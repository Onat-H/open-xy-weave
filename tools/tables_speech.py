# The speech engine's tables (speech.h, speech_lpc.h), for tools/tables.py:
#   speech_excitation  Plaits' lut_lpc_excitation_pulse, int8 stored + 128 (offset binary)
#   speech_reflection  LPCSpeechSynthWordBank's ten reflection-coefficient tables,
#                      each preceded by 0 (code 0: a coefficient no frame of the
#                      word has set yet), Q15; k2 to k9 are /128 upstream, so x 256
#   speech_energy      LPCSpeechSynthWordBank::energy_lut_, verbatim
#   speech_frames      Plaits' five LPC word banks (lpc_speech_synth_words.cc),
#                      decoded as LPCSpeechSynthWordBank::LoadNextWord decodes
#                      them, two words a frame of their table codes:
#                        first   energy 4 bits, period 6, k0 6, k1 6, k2 5, k3 5
#                        second  k4 5, k5 5, k6 5, k7 4, k8 4, k9 4
#                      Plaits decodes a bank into 14 bytes a frame of RAM when
#                      HARMONICS selects it; here every bank stays in flash, 8
#                      bytes a frame.
#   speech_words       each bank's word boundaries (first frames, then its end),
#                      frames counted across the banks
#   speech_banks       where each bank's boundaries start in speech_words, and the end
import re
import sys

# Bit widths of a frame's codes in the order they are packed (first word, then second).
FIRST = [('energy', 4), ('period', 6), ('k0', 6), ('k1', 6), ('k2', 5), ('k3', 5)]
SECOND = [('k4', 5), ('k5', 5), ('k6', 5), ('k7', 4), ('k8', 4), ('k9', 4)]


def array(source, ctype, name):
    match = re.search(r'%s\s+%s\[\d*\]\s*=\s*\{(.*?)\};' % (ctype, re.escape(name)), source, re.S)
    if not match:
        sys.exit(f'{name} not found')
    body = re.sub(r'//[^\n]*', '', match.group(1))
    return [int(v, 0) for v in body.split(',') if v.strip()]


def reverse(byte):
    # BitStream::Reverse
    byte = ((byte >> 4) | (byte << 4)) & 0xff
    byte = ((byte & 0xcc) >> 2) | ((byte & 0x33) << 2)
    return ((byte & 0xaa) >> 1) | ((byte & 0x55) << 1)


class BitStream:
    # Plaits' BitStream, MSB first after reversing each byte.
    def __init__(self, data, at):
        self.data, self.at, self.available, self.bits = data, at, 0, 0

    def get(self, count):
        shift = count
        if count > self.available:
            self.bits = (self.bits << self.available) & 0xffff
            shift -= self.available
            self.bits |= reverse(self.data[self.at])
            self.at += 1
            self.available += 8
        self.bits = (self.bits << shift) & 0xffff
        result = (self.bits >> 8) & 0xff
        self.bits &= 0xff
        self.available -= count
        return result

    def flush(self):
        while self.available:
            self.get(1)


def decode(data):
    # LPCSpeechSynthWordBank::Load and LoadNextWord, as codes: energy and period
    # as their table indices, each coefficient as its index + 1 (0 while unset).
    frames, boundaries, at = [], [], 0
    while at < len(data):
        boundaries.append(len(frames))
        stream = BitStream(data, at)
        frame = {name: 0 for name, _ in FIRST + SECOND}
        while True:
            energy = stream.get(4)
            if energy == 0:
                frame['energy'] = 0
            elif energy == 0xf:
                stream.flush()
                break
            else:
                frame['energy'] = energy
                repeat = stream.get(1)
                frame['period'] = stream.get(6)
                if not repeat:
                    for name, bits in (('k0', 5), ('k1', 5), ('k2', 4), ('k3', 4)):
                        frame[name] = stream.get(bits) + 1
                    if frame['period']:
                        for name, bits in (('k4', 4), ('k5', 4), ('k6', 4), ('k7', 3), ('k8', 3), ('k9', 3)):
                            frame[name] = stream.get(bits) + 1
            frames.append(dict(frame))
        at = stream.at
    return frames, boundaries


def pack(frame, fields):
    word, shift = 0, 0
    for name, bits in fields:
        assert frame[name] < (1 << bits), (name, frame[name])
        word |= frame[name] << shift
        shift += bits
    assert shift <= 32
    return word


def tables(resources, upstream, helpers):
    speech = upstream / 'plaits' / 'dsp' / 'speech'
    controller = (speech / 'lpc_speech_synth_controller.cc').read_text(encoding='utf-8')
    words = (speech / 'lpc_speech_synth_words.cc').read_text(encoding='utf-8')
    excitation = array(resources, 'int8_t', 'lut_lpc_excitation_pulse')
    if len(excitation) != 640:
        sys.exit(f'lut_lpc_excitation_pulse has {len(excitation)} samples, not 640')
    energy = array(controller, 'uint8_t', 'LPCSpeechSynthWordBank::energy_lut_')
    reflection = []
    for i in range(10):
        ctype = 'int16_t' if i < 2 else 'int8_t'
        lut = array(controller, ctype, f'LPCSpeechSynthWordBank::k{i}_lut_')
        reflection += [0] + [v * (1 if i < 2 else 256) for v in lut]
    banks = [array(words, 'uint8_t', f'bank_{b}') for b in range(5)]
    sizes = [int(s) for s in re.findall(r'\{ bank_\d, (\d+) \}', words)]
    if sizes != [len(b) for b in banks]:
        sys.exit(f'word bank sizes {sizes} differ from their data')
    frames, boundaries, starts = [], [], []
    for data in banks:
        decoded, bounds = decode(data)
        if len(decoded) > 1024 or len(bounds) > 32:  # kLPCSpeechSynthMaxFrames, kLPCSpeechSynthMaxWords
            sys.exit('a word bank exceeds Plaits\' frame or word buffer')
        starts.append(len(boundaries))
        base = len(frames) // 2
        boundaries += [base + b for b in bounds] + [base + len(decoded)]
        for frame in decoded:
            frames += [pack(frame, FIRST), pack(frame, SECOND)]
    starts.append(len(boundaries))
    return [
        ("Plaits' LPC excitation pulse, int8 + 128.", 'u8', 'kSpeechExcitation', [v + 128 for v in excitation], 16),
        ("Plaits' LPC reflection coefficient tables, each after a 0, Q15.", 'i16', 'kSpeechReflection', reflection, 12),
        ("Plaits' LPC frame energies, /256.", 'u8', 'kSpeechEnergy', energy, 16),
        ("Plaits' LPC word banks as frames of table codes, two words each.", 'u32', 'kSpeechFrames', frames, 6),
        ("Each LPC word bank's word boundaries, frames counted across the banks.", 'u16', 'kSpeechWords', boundaries, 16),
        ('Where each LPC word bank starts in kSpeechWords, and the end.', 'u8', 'kSpeechBanks', starts, 6),
    ]
