"""A twice-played Wraith Form is -2 in the game; the snapshot must carry 2, not the clamped 1 (Silent A0 attempt 10, n=13)."""
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'overlay'))
from backend import Advisor
Advisor()  # loads the native module, which steam_mcts imports by name
sys.path.insert(0, str(root / 'candidates/sts-ironclad-agent'))
from steam.steam_mcts import power_snapshot

for game_amount, expected in ((-1, 1), (-2, 2), (-3, 3)):
    got = power_snapshot({'id': 'Wraith Form v2', 'amount': game_amount}, 'player')['amount']
    assert got == expected, (game_amount, got)
print('PASS: Wraith Form snapshot keeps the stack count')
