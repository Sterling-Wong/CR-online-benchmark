"""Legacy protocol fixture used by training parity and archive regressions."""

from cr_benchmark import legal_cells, play, serve, wait


def decide(observation):
    forward_row = 12 if observation['owner'] == 0 else 19
    for slot in range(4):
        point = min(legal_cells(observation, slot),
                    key=lambda cell: abs(cell[0] - 4) + abs(cell[1] - forward_row),
                    default=None)
        if point is not None:
            return play(slot, *point)
    return wait()


if __name__ == '__main__':
    serve(decide)
