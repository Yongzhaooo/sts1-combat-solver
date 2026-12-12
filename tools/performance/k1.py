"""Offline source generator for K1. Run via build.py."""
from common import read, write, rep, ov, gen, src, engine, lab
here=lab/'k1'
replace=rep
from kernel import transform,checks
write('native.cpp',checks(read(ov/'native.cpp')))
beam,_,_=transform(read(ov/'loop_beam.h'),None,None)
write('loop_beam.h',beam)
