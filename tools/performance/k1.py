"""Offline source generator for K1. Run via build.py."""
from common import read, write, ov, variant
from kernel import transform, checks

pack = variant != 'hash_only'
write('native.cpp', checks(read(ov/'native.cpp'), pack=pack))
beam, _, _ = transform(read(ov/'loop_beam.h'), None, None, pack=pack, word_hash=variant != 'pack_only')
write('loop_beam.h', beam)
