"""Python SDK for the CR Online Benchmark process protocol."""

import base64
import binascii
import json
import sys

PROTOCOL = 'cr-benchmark.v1'
COLS = 18
ROWS = 32
HAND_SLOTS = 4
_BITMAP_BYTES = COLS * ROWS // 8


def encode_message(message):
    """Encode a single UTF-8 JSON line, including its terminator."""
    return (json.dumps(message, ensure_ascii=False, separators=(',', ':'), allow_nan=False) + '\n').encode('utf-8')


def bitmap_cells(encoded):
    """Expand a row-major placement bitmap into the original booleans."""
    mask = _bitmap(encoded)
    return tuple(tuple(bool(mask & (1 << (row * COLS + col))) for col in range(COLS)) for row in range(ROWS))


def _bitmap(encoded):
    if not isinstance(encoded, str):
        raise ValueError('placement bitmap must be a Base64 string')
    try:
        payload = base64.b64decode(encoded, validate=True)
    except (ValueError, binascii.Error) as error:
        raise ValueError('invalid placement bitmap') from error
    if len(payload) != _BITMAP_BYTES:
        raise ValueError('invalid placement bitmap size')
    return int.from_bytes(payload, 'little')


def is_legal_cell(observation, slot, col, row):
    """Check the hand slot and tile against the current action window."""
    if not (0 <= slot < HAND_SLOTS and 0 <= col < COLS and 0 <= row < ROWS):
        return False
    mask = observation['action_mask']
    entry = mask['placement_masks'].get(str(slot))
    return (mask['hand_slots'][slot] and entry is not None
            and bool(_bitmap(entry['bitmap']) & (1 << (row * COLS + col))))


def legal_cells(observation, slot):
    """Yield legal (column, row) tile coordinates for this hand slot."""
    mask = observation['action_mask']
    entry = mask['placement_masks'].get(str(slot))
    if entry is None or not 0 <= slot < HAND_SLOTS or not mask['hand_slots'][slot]:
        return
    bits = _bitmap(entry['bitmap'])
    while bits:
        bit = bits & -bits
        row, col = divmod(bit.bit_length() - 1, COLS)
        yield col, row
        bits ^= bit


def events_since(observation, sequence=0):
    """Yield events in this message whose sequence is greater than sequence."""
    return (event for event in observation['events'] if event['seq'] > sequence)


def wait():
    return {'kind': 'wait'}


def play(slot, col, row):
    return {'kind': 'play_card', 'hand_slot': slot, 'target_grid': [col, row]}


def activate_ability(source_entity, ability_id):
    return {'kind': 'activate_ability', 'source_entity': source_entity, 'ability_id': ability_id}


def serve(decide, start=None):
    """Serve one match using decide(observation) and optional start(message)."""
    stream_in, stream_out = sys.stdin.buffer, sys.stdout.buffer
    if not (line := stream_in.readline()):
        return
    message = json.loads(line)
    if message.get('protocol') != PROTOCOL or message.get('type') != 'start':
        raise ValueError('expected a cr-benchmark.v1 start message')
    if start is not None:
        start(message)
    stream_out.write(encode_message({'protocol': PROTOCOL, 'type': 'ready'}))
    stream_out.flush()
    for line in stream_in:
        message = json.loads(line)
        if message.get('protocol') != PROTOCOL:
            raise ValueError('unexpected protocol')
        if message.get('type') == 'end':
            return
        if message.get('type') != 'observe':
            raise ValueError('expected an observe message')
        action = decide(message['observation'])
        stream_out.write(encode_message({'protocol': PROTOCOL, 'type': 'action', 'action': action}))
        stream_out.flush()
