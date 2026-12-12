"""Load one extension per process. Never replace the installed module."""
import hashlib
import sys
from pathlib import Path
from common import root, output, variants


def load(mode, runtime=root):
    if not __debug__:
        raise RuntimeError('Assertions must be enabled')
    if mode not in ('ref', *variants):
        raise ValueError(mode)
    lib = runtime/'overlay/build/native' if mode=='ref' else output.parent/mode/'Release'
    sys.path[:0] = [str(runtime/'tools'),str(runtime/'overlay'),str(lib)]
    import overlay_search as ext
    binary = Path(ext.__file__).resolve()
    assert binary.parent == lib, binary
    if mode=='p3':
        ext._p3(15)
    if mode=='same_audit':
        assert ext._same_test()
    if mode=='p4':
        ext._p4(15)
    if mode=='turns':
        assert ext._turn_tags() == [0, 17, 1, 17, 0]
    if mode=='p5':
        from limits import check
        check()
        assert ext._nested()==[0,1,2,1,0]
        ext._p5(500)
    if mode == 'width_cost':
        assert ext._width_scopes() == ['w2048.copy', 'w2048.card', 'w2048.copy', 'shorten.end', 'plan.rest']
    if mode in ('breakdown', 'breakdown_k1', 'copy_members', 'width_cost'):
        assert ext._check_scopes() == ['plan.rest', 'tree.select', 'tree.card',
                                       'tree.select', 'tree.prefix', 'plan.rest']
    if mode == 'hash_only':
        assert ext._collide() and not hasattr(ext, '_keys')
    if mode in ('stream_key','stream_fast','scope_key'):
        assert ext._stream_check()
    if mode in ('k1','k2','audit','breakdown_k1','pack_only','stream_key','stream_fast','scope_key'):
        from check_keys import self_test
        self_test()
        assert ext._collide()
    print('binary', hashlib.sha256(binary.read_bytes()).hexdigest(), flush=True)
    return ext
