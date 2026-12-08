"""PPO Basic 128 launch entry for the contestant protocol."""
from cr_benchmark import serve

from policy import HERE, OnnxPolicy, Seat


def main():
    bundle = HERE / 'model'
    if not (bundle / 'manifest.json').is_file():
        raise SystemExit('缺少 PPO Basic 128 model/manifest.json。请按 bots/moonlight_ppo_basic_128/README.md 准备运行包。')
    model = OnnxPolicy(bundle)
    seat = None

    def start(message):
        nonlocal seat
        seat = Seat(model, message['seat'])

    def decide(observation):
        return seat.decide(observation)

    serve(decide, start=start)


if __name__ == '__main__':
    main()
