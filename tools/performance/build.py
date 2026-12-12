"""Generate one isolated extension from the current repository's built runtime."""
import importlib
import subprocess
import sys
import pybind11
from common import gen, ov, lab, output, src, read, write, rep, variant, variants

if not __debug__ or variant not in variants:
    raise SystemExit('Run with assertions enabled and one of '+', '.join(variants))
if not (gen/'CMakeLists.txt').exists():
    raise SystemExit('Requires a CMake build from tools/build_solver_runtime.py on Windows')
src.mkdir(parents=True, exist_ok=True)
name = 'k2' if variant=='audit' else variant
if variant == 'stream_fast':
    name = 'stream_key'
if variant == 'breakdown_k1':
    name = 'breakdown'
if variant in ('hash_only', 'pack_only'):
    name = 'k1'
if variant in ('copy_members', 'copy_audit', 'same_direct', 'same_skip', 'same_audit'):
    name = 'copy_parts'
cm = read(gen/'CMakeLists.txt')
assert cm.count('set_target_properties')==1
cm = cm.split('set_target_properties')[0]
importlib.import_module(name)
for p in [ov/'native.cpp',gen/'BattleScumSearcher2.cpp',gen/'BattleContext.cpp']:
    if (src/p.name).exists():
        cm = rep(cm,p.as_posix(),(src/p.name).as_posix())
assert (src/'native.cpp').is_file() and (src/'loop_beam.h').is_file()
cm += f'target_include_directories(overlay_search PRIVATE "{src.as_posix()}" "{(lab/name).as_posix()}" "{ov.as_posix()}")\n'
if variant=='audit':
    cm += 'target_compile_definitions(overlay_search PRIVATE K2_AUDIT=1)\n'
write('CMakeLists.txt',cm)
if '--generate-only' not in sys.argv:
    subprocess.run(['cmake','-S',str(src),'-B',str(output),'-G','Visual Studio 17 2022','-A','x64',
                    '-DPYTHON_EXECUTABLE='+sys.executable,'-Dpybind11_DIR='+pybind11.get_cmake_dir()],check=True)
    subprocess.run(['cmake','--build',str(output),'--config','Release','--parallel','4'],check=True)
