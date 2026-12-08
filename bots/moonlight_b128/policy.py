"""Run a frozen CPU policy and decode only advertised actions."""
from hashlib import file_digest, sha256
import json
from pathlib import Path

import numpy as np
import onnxruntime as ort

from encode import PublicEncoder, WIDTH, HEIGHT

HERE = Path(__file__).resolve().parent
LOCK = json.loads((HERE / 'model_lock.json').read_text(encoding='utf-8'))
ASSET_FILES = ('heads.onnx', 'tiles.onnx', 'vocab.json', 'features.npz', 'card_costs.json')


def digest(path):
    with path.open('rb') as stream:
        return file_digest(stream, 'sha256').hexdigest()


def verify_bundle(directory, *, development=False):
    manifest = json.loads((directory / 'manifest.json').read_text(encoding='utf-8'))
    frozen = (manifest['format'] == LOCK['release_format']
              and manifest['input_version'] == LOCK['input_version']
              and manifest['projection'] == LOCK['projection']
              and manifest['onnx_opset'] == LOCK['onnx_opset']
              and manifest['source_binding'] == LOCK['source_binding']
              and manifest['files']['card_costs.json']['sha256'] == LOCK['card_costs_sha256'])
    if not frozen or (not development and (
            manifest['checkpoint']['sha256'] != LOCK['source_sha256']
            or manifest['checkpoint']['policy'] != LOCK['policy'])):
        raise ValueError('B128 运行包身份与 model_lock.json 不符')
    for name in ASSET_FILES:
        resource = directory / name
        entry = manifest['files'][name]
        if resource.stat().st_size != entry['bytes'] or digest(resource) != entry['sha256']:
            raise ValueError(f'B128 资源摘要不符: {name}')
    return manifest


class OnnxPolicy:
    def __init__(self, directory, *, development=False):
        directory = Path(directory)
        self.manifest = verify_bundle(directory, development=development)
        self.vocab = json.loads((directory / 'vocab.json').read_text(encoding='utf-8'))
        clean_vocab = json.dumps(self.vocab, ensure_ascii=False, separators=(',', ':')).encode()
        if sha256(clean_vocab).hexdigest() != LOCK['source_binding']['vocab_sha256']:
            raise ValueError('B128 冻结词表摘要不符')
        with np.load(directory / 'features.npz', allow_pickle=False) as features:
            for name, width in (('card', 28), ('effect', 27)):
                array = features[name + 's']
                if (array.shape != (len(self.vocab) + 2, width) or array.dtype != np.float32
                        or sha256(array.tobytes()).hexdigest() != LOCK['source_binding'][name + '_sha256']):
                    raise ValueError(f'B128 静态特征摘要不符: {name}')
        self.costs = json.loads((directory / 'card_costs.json').read_text(encoding='utf-8'))
        options = ort.SessionOptions()
        options.intra_op_num_threads = 1
        options.inter_op_num_threads = 1
        self.heads, self.tiles = [ort.InferenceSession(str(directory / name), sess_options=options,
                                                      providers=['CPUExecutionProvider'])
                                  for name in ('heads.onnx', 'tiles.onnx')]
        self.head_inputs = {tensor.name for tensor in self.heads.get_inputs()}
        self.tile_inputs = {tensor.name for tensor in self.tiles.get_inputs()}
        self.hidden_size = self.manifest['hidden_size']

    def initial_state(self):
        return tuple(np.zeros((1, 1, self.hidden_size), dtype=np.float32) for _ in range(2))

    def heads_step(self, inputs, state):
        feed = {name: inputs[name][None, None] for name in self.head_inputs - {'h', 'c'}}
        feed['h'], feed['c'] = state
        result = dict(zip((value.name for value in self.heads.get_outputs()), self.heads.run(None, feed), strict=True))
        hidden = result.pop('next_h'), result.pop('next_c')
        return result, hidden

    def tile_logits(self, heads, legal, slot):
        feed = {name: heads[name] for name in self.tile_inputs - {'legal', 'slot'}}
        feed.update(legal=legal[None], slot=np.array([slot], dtype=np.int64))
        return self.tiles.run(None, feed)[0][0]


def sample_kind(what, which, inputs, random):
    """Sample the trained policy under the advertised action mask."""
    kinds = np.asarray(what).reshape(4).astype(np.float64)
    cards = np.asarray(which).reshape(4).astype(np.float64)
    legal_slots = inputs['legal'].any(axis=(1, 2))
    playable = legal_slots & inputs['live_playable']
    kinds[2:] = np.where(inputs['live_abilities'], kinds[2:], -np.inf)
    if inputs['own_flight_card'].any():
        kinds[1:] = -np.inf
    if not playable.any():
        kinds[0] = np.logaddexp(kinds[0], kinds[1])
        kinds[1] = -np.inf
    elif np.isfinite(cards[legal_slots]).any():
        cards_no_mask = np.where(legal_slots, cards, -np.inf)
        card_total = np.logaddexp.reduce(cards_no_mask)
        accept = np.logaddexp.reduce(np.where(playable, cards, -np.inf)) - card_total
        reject = np.logaddexp.reduce(np.where(legal_slots & ~playable, cards, -np.inf)) - card_total
        kinds[0] = np.logaddexp(kinds[0], kinds[1] + reject)
        kinds[1] += accept
    else:
        raise ValueError('卡牌 logits 缺少所有可出手牌')
    return (int((kinds + random.gumbel(size=4)).argmax()),
            int((np.where(playable, cards, -np.inf) + random.gumbel(size=4)).argmax()))


def decode(policy, heads, inputs, obs, bindings):
    # Draw from the same per-seat/tick stream for both backends and path comparisons.
    random = np.random.default_rng([20261209, obs['owner'], obs['tick']])
    kind, slot = sample_kind(heads['what'], heads['which'], inputs, random)
    if kind == 0:
        return {'kind': 'wait'}
    if kind == 1:
        scores = policy.tile_logits(heads, inputs['legal'], slot)
        row, col = divmod(int((scores + random.gumbel(size=scores.shape)).argmax()), WIDTH)
        if not np.isfinite(scores[row * WIDTH + col]) or not inputs['legal'][slot, row, col]:
            raise ValueError('B128 未选出合法落点')
        if obs['owner']:
            col, row = WIDTH - 1 - col, HEIGHT - 1 - row
        return {'kind': 'play_card', 'hand_slot': slot, 'target_grid': [col, row]}
    sources = obs['action_mask']['ability_sources']
    for ability in sorted(obs['players'][obs['owner']]['ability_runtime_states'],
                          key=lambda item: item['source_entity']):
        source = ability['source_entity']
        if source in sources and bindings.get(source) == kind - 2:
            return {'kind': 'activate_ability', 'source_entity': source, 'ability_id': ability['ability_id']}
    raise ValueError('B128 未选出有效技能控制器')


class Seat:
    def __init__(self, policy, owner):
        self.model = policy
        self.encoder = PublicEncoder(policy.vocab, policy.costs, owner)
        self.state = policy.initial_state()

    def decide(self, observation):
        arrays, bindings = self.encoder.encode(observation)
        if observation['tick'] < 90:
            return {'kind': 'wait'}
        heads, self.state = self.model.heads_step(arrays, self.state)
        return decode(self.model, heads, arrays, observation, bindings)
