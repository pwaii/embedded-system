import unittest
from unittest.mock import patch

from tools.fake_device import Firebase, Game


class GameEndTests(unittest.TestCase):
    def test_remaining_is_frozen_after_end_while_heartbeats_continue(self):
        for paused, duration in ((False, 5000), (True, 5000), (False, 25000)):
            with self.subTest(paused=paused, duration=duration), patch("tools.fake_device.now_ms") as clock:
                clock.return_value = 1000
                lines = []
                game = Game(lines.append)
                game.limit_s = 20
                game.start()
                clock.return_value = 1000 + duration
                if paused:
                    game.pause()
                    clock.return_value += 3000
                game.end_game()
                final_turn = next(line for line in lines if line.startswith("TURN,"))
                self.assertEqual(int(final_turn.split(",")[4]), duration)
                self.assertEqual(game.remaining(), 20000 - duration)
                clock.return_value += 10000
                game.tick()
                self.assertEqual(game.remaining(), 20000 - duration)
                self.assertEqual(lines[-1].split(",")[2], "OVER")
                self.assertEqual(int(lines[-1].split(",")[-1]), 20000 - duration)

    def test_next_command_advances_only_while_running(self):
        lines = []
        game = Game(lines.append)
        game.handle_line("CMD,NEXT")
        self.assertEqual(lines[-1], "ERR,CMD,BUSY")
        game.start()
        lines.clear()
        game.handle_line("CMD,NEXT")
        self.assertEqual(lines[0], "ACK,CMD")
        self.assertTrue(lines[1].startswith("TURN,"))
        self.assertTrue(lines[2].startswith("STATE,"))
        self.assertEqual(game.turn_no, 2)
        self.assertEqual(game.player, 2)
        self.assertEqual(len([line for line in lines if line.startswith("TURN,")]), 1)
        game.pause()
        game.handle_line("CMD,NEXT")
        self.assertEqual(lines[-1], "ERR,CMD,BUSY")
        self.assertEqual(game.turn_no, 2)

    def test_bridge_forwards_web_next_command(self):
        bridge = Firebase("https://example.invalid")
        game = Game(lambda line: None)
        game.start()
        with patch.object(bridge, "req", side_effect=[None, {"cmd": "NEXT"}, None]) as request:
            for line in bridge.poll():
                game.handle_line(line)
        self.assertEqual(game.turn_no, 2)
        request.assert_any_call("DELETE", "device/command")


if __name__ == "__main__":
    unittest.main()
