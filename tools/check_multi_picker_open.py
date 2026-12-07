"""The plan's multi-card selection is clicked in one picker; the next picker is not that picker.

Well-Laid Plans retains one card at the end of the turn. Java closes that picker on its single
click and Tools of the Trade opens the next one at once, so screen_type is still HAND_SELECT.
LiveSearch.multi_picker_open must say "closed" then (found by the Silent whole-run acceptance, A0 n=0),
and "open" while the planned picks are still selected in the same picker.
"""
import sys
from collections import deque
from pathlib import Path

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'candidates/sts-ironclad-agent'))
from steam.live_search import LiveSearch

search = LiveSearch.__new__(LiveSearch)
card = lambda uuid: {'uuid': uuid}


def view(screen, hand=(), selected=None):
    state = {'hand': [card(u) for u in hand]}
    if selected is not None:
        state['selected'] = [card(u) for u in selected]
    return {'game': {'screen_type': screen, 'screen_state': state}}


search.pending_multi = {'picked': ['a'], 'remaining': deque()}
assert not search.multi_picker_open(view('NONE')), 'no screen: the picker is closed'
assert search.multi_picker_open(view('HAND_SELECT', hand=['b'], selected=['a'])), 'same picker waits for its confirm'
assert not search.multi_picker_open(view('HAND_SELECT', hand=['a', 'b', 'c'], selected=[])), 'a new picker has no picks selected'
assert search.multi_picker_open(view('HAND_SELECT', hand=['a'])), 'an exporter without selected keeps the old wait'
search.pending_multi = {'picked': ['a'], 'remaining': deque(['b'])}
assert search.multi_picker_open(view('HAND_SELECT', hand=['a', 'b'], selected=[])), 'picks still to click: the picker is open'
print('multi picker transport ok')
