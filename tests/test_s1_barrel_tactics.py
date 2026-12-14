"""S1 Expert and Master barrel deployment geometry on a public pilot frame."""

import json
from pathlib import Path
from itertools import product
import shutil
import subprocess
import sys
import tempfile
import unittest

from referee.protocol import PROTOCOL, SeatProtocol, validate_action
from tests.test_s1_cpp_anchors import DOCKER, ROOT, grid_y, placement, unit, visible
from workspace.sdk.cr_benchmark import encode_message


@unittest.skipUnless(DOCKER or shutil.which("g++"), "requires g++ or CR_TEST_DOCKER=1")
class BarrelTacticsTests(unittest.TestCase):
    def test_barrel_rolls_towards_rushing_wallbreakers(self):
        with tempfile.TemporaryDirectory() as tmp:
            bots = ("expert", "master")
            for name in bots:
                command = [sys.executable, "workspace/cpp/build.py", f"bots/{name}", "--output", str(Path(tmp) / name)]
                if not DOCKER:
                    command.append("--local")
                subprocess.run(command, cwd=ROOT, check=True, timeout=60, capture_output=True)
            for name, seat in product(bots, (0, 1)):
                with self.subTest(bot=name, seat=seat):
                    source = visible(seat, elixir=2.5)
                    source.update(tick=280, phase="normal")
                    source["time"] = {"remaining_ms": 166000, "elapsed_ms": 14000, "elixir_multiplier": 1}
                    # The public frame in 6b06822f shows the two pursuers below the cast;
                    # hand availability and neighboring legal cells isolate aiming geometry.
                    source["entities"] = [
                        unit(seat, False, 10, "Princess", 14561, 16302, 417),
                        unit(seat, False, 11, "ValkyrieHero", 14397, 11921, 2701),
                        unit(seat, False, 12, "Wallbreaker", 14110, 12651, 527),
                        unit(seat, False, 13, "Wallbreaker", 14895, 12623, 527),
                        unit(seat, False, 14, "IceSpirits", 14500, 17499, 343),
                    ]
                    placement(source, seat, 0, 28000015, 2, [(14, 9), (14, 12), (14, 14)])
                    obs = SeatProtocol(seat).observation(source)
                    messages = [
                        {"protocol": PROTOCOL, "type": "start", "seat": seat},
                        {"protocol": PROTOCOL, "type": "observe", "observation": obs},
                        {"protocol": PROTOCOL, "type": "end"},
                    ]
                    execution = subprocess.run(
                        [Path(tmp) / name], input=b"".join(map(encode_message, messages)),
                        capture_output=True, check=True, timeout=6,
                    )
                    _, response = map(json.loads, execution.stdout.splitlines())
                    self.assertEqual(validate_action(response["action"], obs), {
                        "kind": "play_card", "hand_slot": 0, "target_grid": [14, grid_y(seat, 9)],
                    })


if __name__ == "__main__":
    unittest.main()
