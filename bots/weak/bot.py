"""A compact first opponent that cycles available cards toward the left lane."""

from cr_benchmark import legal_cells, play, serve, wait


def decide(observation):
    if observation['tick'] % 40 >= 5:
        return wait()
    owner = observation['owner']
    row = 10 if owner == 0 else 21
    for slot in range(4):
        cells = list(legal_cells(observation, slot))
        if cells:
            col, target_row = min(cells, key=lambda cell: abs(cell[0] - 3) + abs(cell[1] - row))
            return play(slot, col, target_row)
    return wait()


if __name__ == '__main__':
    serve(decide)
