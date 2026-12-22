#!/usr/bin/env python3
"""The sources tests/pipeline_regs_test.cpp is built from, next to gx_decode_verify_fixture.py's output
(--output-dir, the same directory): Aurora's config types and attribute sizes, and the backend's own
populate_pipeline_config, cut out of the real files; and pipeline_fast.cpp beside the two headers of the
test that stand for Aurora's.
"""
import argparse
from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parents[1]
AURORA = ROOT / 'external/dusklight/extern/aurora/lib/gx'


def block(source, signature, end='\n}'):
    start = source.index(signature)
    return source[start:source.index(end, start) + len(end)]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--output-dir', type=Path, required=True)
    out = parser.parse_args().output_dir
    gx, pipeline = (AURORA/'gx.hpp').read_text(), (AURORA/'pipeline.hpp').read_text()
    version = 'constexpr uint32_t GXPipelineConfigVersion'
    types = [block(gx, 'struct AttrConfig {', '\n};'), block(gx, 'struct ShaderConfig {', '\n};'),
             pipeline[pipeline.index(version):pipeline.index('\n', pipeline.index(version))],
             block(pipeline, 'struct PipelineConfig {', '\n};'),
             'constexpr bool efb_has_alpha(GXPixelFmt format) noexcept { return format == GX_PF_RGBA6_Z24; }']
    assert types[-1] in gx
    (out/'pipeline_regs_types.inc').write_text('namespace aurora::gx {\n' + '\n'.join(types) + '\n}\n')
    sizes = (AURORA/'attr_fmt.cpp').read_text()
    (out/'pipeline_regs_sizes.inc').write_text(
        block(sizes, 'u8 comp_type_size(') + '\n' + block(sizes, 'u8 comp_cnt_count(') + '\n')
    backend = (ROOT/'platform/vita/gfx_vgl/backend.cpp').read_text()
    (out/'pipeline_regs_populate.inc').write_text(block(backend, 'void populate_pipeline_config('))
    fast = out/'pipeline_fast'
    (fast/'gx').mkdir(parents=True, exist_ok=True)
    shutil.copy(ROOT/'platform/vita/gfx_vgl/pipeline_fast.cpp', fast)
    for name in ('gx/gx.hpp', 'gx/pipeline.hpp', 'internal.hpp'):
        (fast/name).write_text('#pragma once\n#include "pipeline_regs_host.hpp"\n')


if __name__ == '__main__':
    main()
