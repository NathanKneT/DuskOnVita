#!/usr/bin/env bash
# Host-compiler tests for platform code that does not need the Vita (Linux/WSL).
#
#   tools/host_tests.sh
#
# gcm_nod_test: the nod C API subset on a synthetic GameCube image built in memory.
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
work=${TWV_WORK:-$HOME/twilight-vita-work}
"$repo/tools/fetch_deps.sh" "$work/deps" > /dev/null
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
# Commands in the background are noted in "started" and waited for one by one: bash forgets a job that has
# already ended, and with it that it failed.
started=()
finish_jobs() {
  local job
  for job in "${started[@]}"; do wait "$job"; done
  started=()
}
for compiled in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_GX_FAST_DECODE=$compiled -I "$repo/platform/vita" \
    "$repo/tests/gx_fast_control_test.cpp" "$repo/platform/vita/gfx_vgl/gx_fast_control.cpp" \
    -o "$out/gx_fast_control_$compiled"
  for mode in default off on invalid failed late; do
    "$out/gx_fast_control_$compiled" "$mode"
  done
done
python3 "$repo/tools/gx_decode_verify_fixture.py" --output-dir "$out/gx-oracle"
for compiled in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-copy -Wno-parentheses \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -DTARGET_PC=1 -DTWV_VITA_GX_FAST_DECODE=$compiled \
    -I "$out/gx-oracle" -I "$out/gx-oracle/include" \
    "$repo/tests/gx_decode_verify_test.cpp" -o "$out/gx_decode_verify_$compiled"
  "$out/gx_decode_verify_$compiled"
done
# --vita-fast-lazy-regs: on random commands, every draw has the state the original decoder gives it.
for neon in "" "-D__ARM_NEON=1 -I $repo/tests/fake_neon"; do
  # shellcheck disable=SC2086
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-copy -Wno-parentheses -Wno-address \
    -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=undefined -DTARGET_PC=1 \
    -DTWV_VITA_GX_FAST_DECODE=1 $neon -I "$out/gx-oracle" -I "$out/gx-oracle/include" -I "$repo/platform/vita" \
    "$repo/tests/gx_lazy_regs_test.cpp" -o "$out/gx_lazy_regs_test"
  for mode in "0" "1" "2" "1 alone" "2 wrong"; do
    # shellcheck disable=SC2086
    "$out/gx_lazy_regs_test" $mode & started+=("$!")
  done
  finish_jobs
done
# --vita-fast-pipeline-regs: through Aurora's register handlers and the real pipeline_fast.cpp, a pipeline found by
# the registers is the one its config gives, and every register bit that changes the config changes the key.
python3 "$repo/tools/pipeline_regs_fixture.py" --output-dir "$out/gx-oracle"
for source in "$out/gx-oracle/pipeline_fast/pipeline_fast.cpp" "$repo/tests/pipeline_regs_test.cpp"; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-copy -Wno-parentheses -Wno-implicit-fallthrough \
    -Wno-unused-parameter -fsanitize=address,undefined -DTARGET_PC=1 -DTWV_VITA_GX_FAST_DECODE=1 \
    -I "$out/gx-oracle" -I "$out/gx-oracle/include" -I "$repo/tests" -I "$out/gx-oracle/pipeline_fast" \
    -I "$repo/platform/vita" -I "$repo/platform/vita/gfx_vgl" -c "$source" -o "$out/gx-oracle/$(basename "$source" .cpp).o"
done
${CXX:-g++} -fsanitize=address,undefined "$out/gx-oracle/pipeline_fast.o" "$out/gx-oracle/pipeline_regs_test.o" \
  -o "$out/pipeline_regs_test"
for mode in 0 1 2; do "$out/pipeline_regs_test" "$mode"; done
for mode in 1 2; do "$out/pipeline_regs_test" "$mode" wrong; "$out/pipeline_regs_test" "$mode" slow; "$out/pipeline_regs_test" "$mode" slow 6000; done
python3 "$repo/tools/pipeline_info_reuse_fixture.py" --output-dir "$out"
for mode in off on ref; do
  compiled=1; reference=0
  if [[ "$mode" == off ]]; then compiled=0; fi
  if [[ "$mode" == ref ]]; then reference=1; fi
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_GX_FAST_DECODE=$compiled -DTWV_GX_DECODE_REF=$reference \
    -I "$repo/external/dusklight/extern/aurora/include" -I "$out" -I "$repo/platform/vita" \
    "$repo/tests/pipeline_info_reuse_test.cpp" -o "$out/pipeline_info_reuse_$mode"
  "$out/pipeline_info_reuse_$mode"
done
python3 "$repo/tools/fragment_texcoord_test_fixture.py" --output-dir "$out/fragment-cg"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -DFMT_HEADER_ONLY -fsanitize=address,undefined \
  -I "$repo/platform/vita" -I "$repo/external/dusklight/extern/aurora/include" \
  -I "$work/deps/fmt/include" -I "$out/fragment-cg" \
  "$repo/tests/fragment_texcoord_test.cpp" -o "$out/fragment_texcoord_test"
"$out/fragment_texcoord_test"
# --vita-gxm-shared-scales: the same generator, its text with the scales put back.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -DFMT_HEADER_ONLY -fsanitize=address,undefined \
  -I "$repo/platform/vita" -I "$repo/external/dusklight/extern/aurora/include" \
  -I "$work/deps/fmt/include" -I "$work/deps/xxhash" -I "$out/fragment-cg" \
  "$repo/tests/shared_scales_test.cpp" -o "$out/shared_scales_test"
"$out/shared_scales_test"
# The vertex shaders' texts run as C++. --vita-gxm-texgen=all: against the coordinates the CPU computes.
# --vita-gxm-leaf-instances: an instance against the same vertex moved and coloured by the CPU.
python3 "$repo/tools/texgen_all_fixture.py" --output-dir "$out/fragment-cg"
for test in texgen_all leaf_instances; do
for texts in "" "-DTWV_SHADER_TEXTS=\"${test}_texts.inc\""; do
  # shellcheck disable=SC2086
  ${CXX:-g++} -std=c++20 -g -Wall -Wextra -Werror -ffp-contract=off -DFMT_HEADER_ONLY -fsanitize=address,undefined $texts \
    -I "$repo/platform/vita" -I "$repo/external/dusklight/extern/aurora/include" -I "$work/deps/fmt/include" \
    -I "$work/deps/xxhash" -I "$out/fragment-cg" "$repo/tests/${test}_test.cpp" -o "$out/${test}_test"
  if [[ -z "$texts" ]]; then
    "$out/${test}_test" "$out/fragment-cg/${test}_texts.txt"
    python3 "$repo/tools/texgen_all_fixture.py" --texts "$out/fragment-cg/${test}_texts.txt" \
      --output "$out/fragment-cg/${test}_texts.inc"
  else "$out/${test}_test"; fi
done
done
# --vita-gxm-screen-copy: which copies of the screen are kept, and the marker the game's patch puts before them.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/screen_copy_test.cpp" -o "$out/screen_copy_test"
"$out/screen_copy_test" "$repo/patches/dusklight/0102-vita-kept-screen-copy.patch"
# --vita-shader-wait: the shaders compiled while the game plays on, and the ones it waits for.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/background_compile_test.cpp" -o "$out/background_compile_test" -pthread
"$out/background_compile_test"
# --vita-gxm-light-loop: the same generator, its loop over the lights written out.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -DFMT_HEADER_ONLY -fsanitize=address,undefined \
  -I "$repo/platform/vita" -I "$repo/external/dusklight/extern/aurora/include" \
  -I "$work/deps/fmt/include" -I "$work/deps/xxhash" -I "$out/fragment-cg" \
  "$repo/tests/light_loop_test.cpp" -o "$out/light_loop_test"
"$out/light_loop_test"
python3 "$repo/tools/fragment_texcoord_test_fixture.py" --output-dir "$out/fragment-cg-v59" \
  --vita-source-commit bb52f1cf0b0f336c2db1e1da0d3283573da5ac45
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -DFMT_HEADER_ONLY -fsanitize=address,undefined \
  -I "$repo/platform/vita" -I "$repo/external/dusklight/extern/aurora/include" \
  -I "$work/deps/fmt/include" -I "$out/fragment-cg-v59" \
  "$repo/tests/fragment_texcoord_test.cpp" -o "$out/fragment_texcoord_v59_negative"
python3 - "$out/fragment_texcoord_v59_negative" <<'PY'
import signal,subprocess,sys
for mode,reason in [('--coordinates-only','sample.divide==referenceDivide'),
                    ('--unused-stage-only','sample.map==unsigned(s.texMapId)&&sample.coord==unsigned(s.texCoordId)')]:
    result=subprocess.run([sys.argv[1],mode],capture_output=True,text=True)
    assert result.returncode==-signal.SIGABRT,(mode,result.returncode,result.stderr)
    assert reason in result.stderr,(mode,result.stderr)
    assert 'AddressSanitizer:' not in result.stderr and 'runtime error:' not in result.stderr,result.stderr
    print('Expected V59 shader assertion:',mode)
PY
for test in render_bundle_control compact_st resident_geometry memory_policy submit_batch texture_upload texture_conversion_cache system_usage small_packet_cache staging_policy write_class_cache clock_policy fast_shadow_collect fast_actors fast_rnd visual_skips fast_painter settings_page; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$repo/platform/vita" "$repo/tests/${test}_test.cpp" -o "$out/${test}_test"
  "$out/${test}_test"
done
python3 "$repo/tools/clock_policy_test_fixture.py" --output "$out/clock_entry_fixture.inc"
for benchmark in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_BENCHMARK=$benchmark -I "$repo/platform/vita" -I "$out" \
    "$repo/tests/clock_entry_test.cpp" -o "$out/clock_entry_test_$benchmark"
  "$out/clock_entry_test_$benchmark"
done
# Play profile: the same entry in a build with a GPU selector (every profile path present).
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -DTWV_VITA_BENCHMARK=0 -DTWV_TEST_PLAY_PROFILE=1 -I "$repo/platform/vita" -I "$out" \
  "$repo/tests/clock_entry_test.cpp" -o "$out/clock_entry_test_profile"
"$out/clock_entry_test_profile"
# --vita-cpu-counters against a fake Perf module.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I "$repo/tests/fake_perf" \
  -I "$repo/platform/vita" "$repo/tests/cpu_counters_test.cpp" -o "$out/cpu_counters_test"
"$out/cpu_counters_test"
# How a test run ends ("quit", the time limit, a chain), and the counts of a profile-guided build on their way
# from the console's file to the compiler's (tools/vita_pgo.sh).
for source in tests/run_end_test.cpp platform/vita/runtime/input_script.cpp platform/vita/runtime/run_control.cpp; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize=vptr -DTWV_PGO_COUNTS=1 \
    -DTARGET_PC=1 -I "$repo/tests/fake_run" -I "$repo/platform/vita" -isystem "$repo/external/dusklight/extern/aurora/include" \
    -c "$repo/$source" -o "$out/run-end-$(basename "$source" .cpp).o" & started+=("$!")
done
finish_jobs
${CXX:-g++} -fsanitize=address,undefined "$out"/run-end-*.o -o "$out/run_end_test"
mkdir -p "$out/run-end"
"$out/run_end_test" "$out/run-end"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I "$repo/tests/fake_run" \
  -I "$repo/platform/vita" "$repo/tests/profile_counts_test.cpp" "$repo/platform/vita/runtime/profile_counts.cpp" \
  -o "$out/profile_counts_test"
"$out/profile_counts_test" "$out/profile-counts"
bash "$repo/tests/pgo_merge_test.sh" "$out/profile-counts/profile_counts.bin"
# The console's logs, read by the tour report.
python3 "$repo/tests/bench_report_test.py"
# The game's settings file when the card refuses to replace it (patches/dusklight/0051 and 0101).
python3 "$repo/tools/patched_game_files.py" "$repo" "$out/config-replace" src/dusk/config.cpp > /dev/null
{ sed -n '/^std::filesystem::path GetTempConfigJsonPath/,/^template/p' "$out/config-replace/src/dusk/config.cpp" | sed '$d'
  sed -n '/^void load_from_user_preferences/,/^}/p' "$out/config-replace/src/dusk/config.cpp"; } > "$out/config-replace/config_replace.inc"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -DTARGET_VITA=1 -I "$out/config-replace" \
  "$repo/tests/config_replace_test.cpp" -o "$out/config_replace_test"
"$out/config_replace_test" "$out/config-replace/card"
python3 "$repo/tools/copy_stream_test_fixture.py" --output-dir "$out/copy-stream"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -DTARGET_VITA=1 \
  -I "$out/copy-stream" "$repo/tests/copy_stream_test.cpp" -o "$out/copy_stream_test"
"$out/copy_stream_test"
${CXX:-g++} -std=c++20 -O1 -DTARGET_VITA=1 -Werror=frame-larger-than=8192 -I "$out/copy-stream" \
  -c "$repo/tests/copy_stream_frame_check.cpp" -o "$out/copy_stream_frame_vita.o"
if ${CXX:-g++} -std=c++20 -O1 -DTARGET_VITA=0 -Werror=frame-larger-than=8192 -I "$out/copy-stream" \
    -c "$repo/tests/copy_stream_frame_check.cpp" -o "$out/copy_stream_frame_original.o" 2>/dev/null; then
  echo "copy_stream frame check: the original 64 KiB buffer unexpectedly fits 8 KiB" >&2; exit 1
fi
echo "copy_stream frame check: Vita variant under 8 KiB; original 64 KiB frame rejected"
python3 "$repo/tools/cpu_cost_probe_fixture.py" \
  --source "$repo/platform/vita/gfx_vgl/backend.cpp" --output-dir "$out"
for timers in 0 1; do
  for test in cpu_cost_probe cpu_cost_backend; do
    ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
      -DTWV_VITA_DRAW_TIMERS=$timers -I "$repo/platform/vita" -I "$out" \
      "$repo/tests/${test}_test.cpp" -o "$out/${test}_test_$timers"
    if [[ "$test" == cpu_cost_probe ]]; then
      "$out/${test}_test_$timers" --emit-receipts "$out/cpu_cost_receipts_$timers.jsonl"
      PYTHONPATH="$repo/tools" python3 - "$out/cpu_cost_receipts_$timers.jsonl" "$timers" <<'PY'
import json, sys
from pathlib import Path
from vita_cpu_cost_report import complete_reports, summarize
rows=[json.loads(line) for line in Path(sys.argv[1]).read_text().splitlines()]
reports, partial=complete_reports(rows)
assert len(reports)==1 and not partial
assert summarize(reports)['timers_enabled']==int(sys.argv[2])
print('cpu_cost_report: actual production JSONL agrees with strict consumer')
PY
    else
      "$out/${test}_test_$timers"
    fi
  done
done
python3 "$repo/tools/write_class_test_fixture.py" --source "$repo/platform/vita/gfx_vgl/gpu_api.cpp" \
  --output "$out/write_class_native_fixture.inc"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$out" "$repo/tests/write_class_native_test.cpp" -o "$out/write_class_native_test"
"$out/write_class_native_test"
for compiled in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_RENDER_BUNDLE=$compiled -I "$repo/platform/vita" \
    "$repo/tests/render_bundle_abi_test.cpp" "$repo/platform/vita/gfx_vgl/bundle_options.cpp" \
    -o "$out/render_bundle_abi_$compiled"
  "$out/render_bundle_abi_$compiled"
done
python3 "$repo/tools/render_bundle_sdk_test_fixture.py" --output "$out/render_bundle_sdk_fixture.inc"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$out" "$repo/tests/render_bundle_sdk_test.cpp" -o "$out/render_bundle_sdk_test"
"$out/render_bundle_sdk_test"
python3 "$repo/tools/pinned_vitagl_mip_fixture.py" \
  --source "$work/deps/vitagl/source/utils/gpu_utils.c" \
  --output "$out/pinned_vitagl_mipmap_fixture.inc"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$out" "$repo/tests/pinned_vitagl_mip_test.cpp" -o "$out/pinned_vitagl_mip_test"
"$out/pinned_vitagl_mip_test"
python3 "$repo/tools/vitagl_uniform_test_fixture.py" \
  --archive "$work/deps/_archives/vitagl-7635e3ceb3c52e34ca2e51d2281628d6c756a35b.tar.gz" \
  --output "$out/vitagl_uniform_fixture.inc"
for ffp in 0 1; do
  ffp_flags=(); if ((ffp)); then ffp_flags=(-DHAVE_FFP_SHADER_SUPPORT=1); fi
  ${CC:-gcc} -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    "${ffp_flags[@]}" -I "$out" "$repo/tests/vitagl_uniform_reservation_test.c" -o "$out/vitagl_uniform_test_$ffp"
  "$out/vitagl_uniform_test_$ffp"
done
python3 "$repo/tools/texture_upload_test_fixture.py" "$repo" "$out"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -DTWV_TEXTURE_UPLOAD_LIFECYCLE_TEST -I "$out" "$repo/tests/texture_upload_test.cpp" -o "$out/texture_upload_lifecycle"
"$out/texture_upload_lifecycle"
python3 "$repo/tools/clip_pipeline_test_fixture.py" "$repo" "$out"
${CXX:-g++} -std=c++20 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/clip_bounds_test.cpp" -o "$out/clip_bounds_test"
"$out/clip_bounds_test"
for compiled in 0 1; do
  ${CXX:-g++} -std=c++20 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_VERTEX_CULL=$compiled -DTWV_VITA_CACHE_VALIDATE=1 -I "$repo/platform/vita" -I "$out" \
    "$repo/tests/clip_pipeline_test.cpp" -o "$out/clip_pipeline_test_$compiled"
  "$out/clip_pipeline_test_$compiled"
done
python3 "$repo/tools/shadow_image_test_fixture.py" "$repo" "$out"
for vita in 0 1; do
  for compiled in 0 1; do
    ${CXX:-g++} -std=c++20 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
      -DTARGET_PC=1 -DTARGET_VITA=$vita -DTWV_TEST_SHADOW_COMPILED=$compiled \
      -I "$repo/platform/vita" -I "$out" "$repo/tests/shadow_image_test.cpp" -o "$out/shadow_image_${vita}_$compiled"
    "$out/shadow_image_${vita}_$compiled"
  done
done
python3 - "$repo/platform/vita/gfx_vgl/vertex.cpp" "$out/vertex_decoder_selector.inc" <<'PY'
from pathlib import Path
import sys
source=Path(sys.argv[1]).read_text();start=source.index('extern "C" int twv_vita_stream_decode_select(')
end=source.index('\n}',start)+2
selectors=source[start:end]
start=source.index('extern "C" int twv_vita_neon_compare_select(');end=source.index('\n}',start)+2
selectors+='\n'+source[start:end]
start=source.index('extern "C" int twv_vita_vertex_cull_select(');end=source.index('\n}',start)+2
selectors+='\n'+source[start:end]
for name in ('twv_vita_sparse_spans_select','twv_vita_small_packets_select','twv_vita_uncached_staging_select'):
    start=source.index('extern "C" int '+name+'(');end=source.index('\n}',start)+2
    selectors+='\n'+source[start:end]
Path(sys.argv[2]).write_text(selectors)
PY
for compiled in 0 1; do
  ${CXX:-g++} -std=c++20 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_TEST_STREAM_COMPILED=$compiled -I "$repo/platform/vita" -I "$out" \
    "$repo/tests/vertex_decoder_control_test.cpp" -o "$out/vertex_decoder_control_$compiled"
  "$out/vertex_decoder_control_$compiled"
done
python3 "$repo/tools/xf_fifo_test_fixture.py" "$repo" "$out"
${CXX:-g++} -std=c++20 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" -I "$out" "$repo/tests/xf_fifo_test.cpp" -o "$out/xf_fifo_test"
"$out/xf_fifo_test"
mkdir -p "$out/fake-game"
for header in d/actor/d_a_alink.h d/d_com_inf_game.h d/d_item.h dusk/main.h \
              f_op/f_op_actor_mng.h f_op/f_op_overlap_mng.h f_pc/f_pc_manager.h m_Do/m_Do_graphic.h; do
  mkdir -p "$out/fake-game/$(dirname "$header")"; touch "$out/fake-game/$header"
done
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -include "$repo/tests/fixtures/benchmark_game_stub.hpp" \
  -I "$out/fake-game" -I "$repo/platform/vita" \
  "$repo/tests/benchmark_fixture_test.cpp" "$repo/platform/vita/benchmark/fixture.cpp" \
  -o "$out/benchmark_fixture_test"
for mode in off wrong-stage 30hz 60hz variable catchup; do "$out/benchmark_fixture_test" "$mode"; done
python3 - "$repo" "$out/warmup-golden.bin" <<'PY'
from pathlib import Path
import sys
sys.path.insert(0,str(Path(sys.argv[1])/'tools'))
from vita_shader_warmup import encode_bundle
Path(sys.argv[2]).write_bytes(encode_bundle([(1,b'vertex_source'),(2,b'fragment_source')]))
PY
for warmup in 0 1; do
  for capture in 0 1; do
    ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
      -DTWV_VITA_SHADER_WARMUP=$warmup -DTWV_VITA_SHADER_SOURCE_CAPTURE=$capture \
      -I "$repo/platform/vita" "$repo/tests/shader_preparation_test.cpp" \
      "$repo/platform/vita/gfx_vgl/shader_preparation.cpp" -o "$out/preparation_$warmup$capture"
    "$out/preparation_$warmup$capture" "$out/warmup-golden.bin" "$out/preparation-data-$warmup$capture"
  done
done
# The bundle packaged in the VPK (TWV_VITA_APP_WARMUP_BUNDLE): app0: only when the data folder has none.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -DTWV_VITA_SHADER_WARMUP=1 -DTWV_VITA_SHADER_SOURCE_CAPTURE=0 -DTWV_VITA_APP_WARMUP_BUNDLE=1 \
  -I "$repo/platform/vita" "$repo/tests/shader_preparation_test.cpp" \
  "$repo/platform/vita/gfx_vgl/shader_preparation.cpp" -o "$out/preparation_app"
"$out/preparation_app" "$out/warmup-golden.bin" "$out/preparation-data-app"
# Start-up screens: disc image checks, the message per problem, font, wrap and progress bar.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/startup_check_test.cpp" -o "$out/startup_check_test"
"$out/startup_check_test"
python3 "$repo/tools/counter_batch_test_fixture.py" --output-dir "$out"
for batched in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_BATCH_COUNTERS=$batched -I "$repo/platform/vita" -I "$out" \
    "$repo/tests/counter_batch_test.cpp" -o "$out/counter_batch_test_$batched"
  "$out/counter_batch_test_$batched"
done
python3 "$repo/tools/vertex_setup_test_fixture.py" --output-dir "$out/vertex-setup"
for lazy in 0 1; do
  for planned in 0 1; do
    for stream in 0 1; do
      ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-copy \
        -DTARGET_PC=1 -DTWV_VITA_LAZY_VERTEX_PLAN=$lazy -DTWV_VITA_PLANNED_FETCH=$planned \
        -DTWV_VITA_STREAM_DECODE=$stream -fsanitize=address,undefined -fno-omit-frame-pointer \
        -I "$repo/platform/vita" -I "$repo/external/dusklight/extern/aurora/include" -I "$out/vertex-setup" \
        "$repo/tests/vertex_setup_test.cpp" -o "$out/vertex_setup_${lazy}_${planned}_${stream}"
      "$out/vertex_setup_${lazy}_${planned}_${stream}"
    done
  done
done
# Disc images: the nod C API (gcm_nod_test) and the containers, the start-up search and probe
# (disc_image_test), with miniz as the Vita build links it (GCZ blocks).
${CC:-gcc} -O1 -g -c "$work/deps/miniz/miniz.c" -I "$work/deps/miniz" -o "$out/miniz.o"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
  -I "$work/deps/nodheaders/nod-ffi/include" -I "$repo/platform/vita" -isystem "$work/deps/miniz" \
  "$repo/tests/gcm_nod_test.cpp" "$repo/platform/vita/disc/gcm_nod.cpp" "$out/miniz.o" -o "$out/gcm_nod_test"
"$out/gcm_nod_test"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -isystem "$work/deps/nodheaders/nod-ffi/include" -I "$repo/platform/vita" -isystem "$work/deps/miniz" \
  "$repo/tests/disc_image_test.cpp" "$repo/platform/vita/disc/disc_locate.cpp" "$repo/platform/vita/disc/disc_file.cpp" \
  "$out/miniz.o" -o "$out/disc_image_test"
"$out/disc_image_test"
# The image read without the C library's stdio, alone and through the nod API; and the game's compressed files
# unpacked by runs (on the console with NEON, here also through the stand-in), against what the streams say.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -isystem "$work/deps/nodheaders/nod-ffi/include" -I "$repo/platform/vita" -isystem "$work/deps/miniz" \
  "$repo/tests/disc_file_test.cpp" "$repo/platform/vita/disc/disc_file.cpp" "$repo/platform/vita/disc/gcm_nod.cpp" \
  "$out/miniz.o" -o "$out/disc_file_test"
"$out/disc_file_test"
for neon in "" "-D__ARM_NEON -I $repo/tests/fake_neon"; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined $neon \
    -I "$repo/platform/vita" "$repo/tests/fast_unpack_test.cpp" -o "$out/fast_unpack_test"
  "$out/fast_unpack_test"
done
# What only the Vita build would notice: the include folder of a game file that reads one of the port's headers.
python3 "$repo/tools/patch_includes_check.py"
# The searches of a load (patches/dusklight/0105): an actor's entry by its name, a mod's file of an archive.
python3 "$repo/tools/patched_game_files.py" "$repo" "$out/lookups" libs/JSystem/src/JKernel/JKRArchivePri.cpp \
  libs/JSystem/include/JSystem/JKernel/JKRArchive.h > /dev/null
python3 "$repo/tools/loading_lookups_fixture.py" "$out" "$out/lookups"
${CXX:-g++} -std=c++20 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
  -DTARGET_VITA=1 -I "$repo/platform/vita" -I "$out" "$repo/tests/loading_lookups_test.cpp" -o "$out/loading_lookups_test"
"$out/loading_lookups_test"
# Language and confirm button (runtime/player_settings.hpp), with the input script's CROSS/CIRCLE.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/player_settings_test.cpp" -o "$out/player_settings_test"
"$out/player_settings_test"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
  -I "$repo/platform/vita" \
  "$repo/tests/scratch_alloc_test.cpp" -o "$out/scratch_alloc_test"
"$out/scratch_alloc_test"
# G0: the pacing window is shared (gpu_common.cpp); its vitaGL counters are the backend's
# pacing_report (gpu_api.cpp). The harness joins both through a one-entry backend table.
python3 - "$repo/platform/vita/gfx_vgl/gpu_common.cpp" "$repo/platform/vita/gfx_vgl/gpu_api.cpp" \
  "$out/profile_receipts_function.inc" <<'PY'
from pathlib import Path
import sys
common=Path(sys.argv[1]).read_text();start=common.index('void profile_receipts(const TwvGpuBackend& backend,uint64_t now) {')
end=common.index('\nvoid memory_receipts(',start)
vgl=Path(sys.argv[2]).read_text();vstart=vgl.index('void vgl_pacing_report() {')
vend=vgl.index('\nvoid capture_frame(',vstart)
Path(sys.argv[3]).write_text(vgl[vstart:vend]+'\n'+common[start:end])
PY
for timers in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_DRAW_TIMERS=$timers -I "$repo/platform/vita" -I "$out" \
    "$repo/tests/frame_pacing_test.cpp" -o "$out/frame_pacing_test_$timers"
  "$out/frame_pacing_test_$timers"
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_DRAW_TIMERS=$timers -I "$repo/platform/vita" \
    "$repo/tests/draw_profile_test.cpp" -o "$out/draw_profile_test_$timers"
  "$out/draw_profile_test_$timers"
done
# Exercise the real patched dependency function, not a reimplementation of its
# cursor arithmetic. The pinned default build uses the non-speedhack ring.
python3 - "$work/deps/vitagl/source/vgl.c" "$out/vitagl_scratch_function.inc" <<'PY'
from pathlib import Path
import sys
source = Path(sys.argv[1]).read_text()
start = source.index('uint8_t *vgl_reserve_data_pool(uint32_t size) {')
end = source.index('\n}\n', start) + 3
Path(sys.argv[2]).write_text(source[start:end])
PY
${CC:-gcc} -std=c11 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
  -I "$out" "$repo/tests/vitagl_scratch_test.c" -o "$out/vitagl_scratch_test"
"$out/vitagl_scratch_test"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
  -I "$repo/platform/vita" \
  "$repo/tests/gpu_vertex_contract_test.cpp" -o "$out/gpu_vertex_contract_test"
"$out/gpu_vertex_contract_test"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
  -I "$repo/platform/vita" \
  "$repo/tests/vertex_stream_test.cpp" -o "$out/vertex_stream_test"
"$out/vertex_stream_test"
for probed in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_VERTEX_WORK_PROBE=$probed -I "$repo/platform/vita" \
    "$repo/tests/vertex_work_probe_test.cpp" -o "$out/vertex_work_probe_test_$probed"
  "$out/vertex_work_probe_test_$probed"
done
# Compile the actual patched process_to function in both execution modes. No SDK
# or game build is needed; Thread must retain its original synchronization.
mkdir -p "$out/aurora/lib/gx"
cp "$repo/external/dusklight/extern/aurora/lib/gx/fifo.cpp" "$out/aurora/lib/gx/fifo.cpp"
cp "$repo/external/dusklight/extern/aurora/lib/gx/fifo.hpp" "$out/aurora/lib/gx/fifo.hpp"
patch -s -p1 -d "$out/aurora" < "$repo/patches/aurora/0001-vita-inline-gpu-fifo.patch"
# 0007 (T2) turns the mode into a start-up choice; the same function must behave as before in both.
patch -s -p1 -d "$out/aurora" < "$repo/patches/aurora/0007-vita-gx-worker-thread.patch"
python3 - "$out/aurora/lib/gx/fifo.cpp" "$out/fifo_process_function.inc" <<'PY'
from pathlib import Path
import sys
source=Path(sys.argv[1]).read_text()
start=source.index('void process_to(uint64_t target, std::memory_order order) noexcept {')
end=source.index('\n}\n',start)+3
Path(sys.argv[2]).write_text(source[start:end])
PY
for thread in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
    -DTWV_TEST_THREAD=$thread -I "$out" "$repo/tests/fifo_inline_test.cpp" -o "$out/fifo_test_$thread"
  "$out/fifo_test_$thread"
done
# --vita-frame-overlap (0009's FIFO and frontend files on top of 0001/0007; its command processor
# hooks need the earlier processor patches, which the build applies): the same process_to, and the
# new FIFO functions, extracted from the patched file, with the state machine.
mkdir -p "$out/aurora/lib/dolphin/gx"
cp "$repo/external/dusklight/extern/aurora/lib/dolphin/gx/GXManage.cpp" "$out/aurora/lib/dolphin/gx/"
cp "$repo/external/dusklight/extern/aurora/lib/dolphin/gx/GXAurora.cpp" "$out/aurora/lib/dolphin/gx/"
python3 - "$repo/patches/aurora/0009-vita-frame-overlap.patch" "$out/frame_overlap_fifo.patch" <<'PY'
import re, sys
from pathlib import Path
parts = re.split(r'(?m)^(?=--- a/)', Path(sys.argv[1]).read_text())
keep = [p for p in parts if p.startswith('--- a/') and not p.startswith('--- a/lib/gx/command_processor.cpp')]
assert len(keep) == 4, [p.splitlines()[0] for p in keep]
Path(sys.argv[2]).write_text(''.join(keep))
PY
patch -s -p1 -d "$out/aurora" < "$out/frame_overlap_fifo.patch"
python3 - "$out/aurora/lib/gx/fifo.cpp" "$out/fifo_process_function.inc" "$out/frame_overlap_fifo_functions.inc" <<'PY'
from pathlib import Path
import sys
source=Path(sys.argv[1]).read_text()
start=source.index('void process_to(uint64_t target, std::memory_order order) noexcept {')
end=source.index('\n}\n',start)+3
assert Path(sys.argv[2]).read_text()==source[start:end], 'patch 0009 changed process_to'
start=source.index('uint64_t publish_frame() noexcept {')
end=source.index('uint64_t wait_us() noexcept { return sWaitUs; }\n',start)
end=source.index('\n',end)+1
Path(sys.argv[3]).write_text(source[start:end])
PY
for thread in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_TEST_THREAD=$thread -I "$out" -I "$repo/platform/vita" "$repo/tests/frame_overlap_test.cpp" \
    -o "$out/frame_overlap_test_$thread"
  "$out/frame_overlap_test_$thread"
done
# Exercise the production uniform upload/release functions with a GL recorder.
# Both enabled and rollback builds must produce the same live object contents.
python3 - "$repo/platform/vita/gfx_vgl/gpu_api.cpp" "$out" "$repo/tools" <<'PY'
from pathlib import Path
import sys
sys.path.insert(0,sys.argv[3])
from vgl_backend_source import exported,function
source=Path(sys.argv[1]).read_text();out=Path(sys.argv[2])
start=source.index('using ProgramKey = ');end=source.index('\nstd::vector<ProgramInfo>',start)
(out/'uniform_program_info.inc').write_text(source[start:end])
start=source.index('void uniform4(');end=source.index('\nGLuint compile_native(',start)
body=source[start:end]
(out/'uniform_submission_functions.inc').write_text(body+'\n'+exported(function(source,'program_delete'))+'\n')
PY
for cached in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_UNIFORM_CACHE=$cached -I "$repo/platform/vita" -I "$out" \
    "$repo/tests/uniform_submission_test.cpp" -o "$out/uniform_submission_test_$cached"
  "$out/uniform_submission_test_$cached"
done
# Compile the real Cg shader-stage ownership and linked-program lifecycle in
# cache and rollback modes. Native-style stage refs keep shared objects alive.
python3 - "$repo/platform/vita/gfx_vgl/gpu_api.cpp" "$out/shader_program_functions.inc" "$repo/tools" <<'PY'
from pathlib import Path
import sys
sys.path.insert(0,sys.argv[3])
from vgl_backend_source import exported,function
source=Path(sys.argv[1]).read_text()
start=source.index('GLuint compile_native(');end=source.index('\n}\n\nnamespace {\nint vgl_init()',start)
body=source[start:end]
Path(sys.argv[2]).write_text(body+'\n'+exported(function(source,'program'))+'\n'+
                             exported(function(source,'program_delete'))+'\n')
PY
for cached in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_SHADER_STAGE_CACHE=$cached -I "$repo/platform/vita" -I "$out" \
    "$repo/tests/shader_program_test.cpp" -o "$out/shader_program_test_$cached"
  "$out/shader_program_test_$cached"
done
# Compile the real decoder fetch (and its endian readers), with the previous
# arithmetic and the exact exponent construction, against exhaustive formats.
python3 - "$repo/platform/vita/gfx_vgl/vertex.cpp" "$out/vertex_fetch_function.inc" <<'PY'
from pathlib import Path
import sys
source=Path(sys.argv[1]).read_text()
start=source.index('inline uint16_t rd16(')
end=source.index('\ninline V4 fetch_color(',start)
Path(sys.argv[2]).write_text(source[start:end])
PY
for fast in 0 1; do
 for dispatch in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_FAST_FIXED_SCALE=$fast -DTWV_VITA_ATTR_DISPATCH=$dispatch \
    -I "$repo/platform/vita" -I "$out" \
    "$repo/tests/vertex_fetch_test.cpp" -o "$out/vertex_fetch_test_${fast}_${dispatch}"
  "$out/vertex_fetch_test_${fast}_${dispatch}"
 done
done
python3 - "$repo/platform/vita/gfx_vgl/vertex.cpp" "$repo/external/dusklight/extern/aurora/lib/gx/gx.hpp" "$out" <<'PY'
from pathlib import Path
import sys
source=Path(sys.argv[1]).read_text();gx=Path(sys.argv[2]).read_text();out=Path(sys.argv[3])
data=[]
for name in ('AttrConfig','ColorChannelConfig','TcgConfig'):
    start=gx.index('struct '+name+' {');end=gx.index('\n};',start)+3
    data.append(gx[start:end])
(out/'vertex_stage_types.inc').write_text('\n'.join(data))
start=source.index('struct V3 {');end=source.index('inline float dot3(',start)
parts=[source[start:end]]
start=source.index('inline uint16_t rd16(');end=source.index('struct Decoded {',start)
parts.append(source[start:end])
start=end;end=source.index('class VertexStage {',start);parts.append(source[start:end])
start=end;end=source.index('  // GX lighting_func',start);parts.append(source[start:end])
start=source.index('  unsigned source_spans(');end=source.index('  uint32_t indexed_array_mask(',start)
parts.append(source[start:end])
start=source.index('  const aurora::gx::ShaderConfig& cfg;',end)
end=source.index('};\n} // namespace',start)+2;parts.append(source[start:end])
(out/'vertex_stage_decode.inc').write_text('\n'.join(parts))
(out/'vertex_scalar_color_reference.inc').write_text(source[source.index('inline uint16_t rd16('):source.index('struct Decoded {')])
PY
python3 "$repo/tools/small_packet_test_fixture.py" --output-dir "$out"
for lazy in 0 1; do
 for validate in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTARGET_PC=1 -DTWV_VITA_LAZY_VERTEX_PLAN=$lazy -DTWV_VITA_CACHE_VALIDATE=$validate -I "$repo/platform/vita" -I "$out" \
    -I "$repo/external/dusklight/extern/aurora/include" \
    "$repo/tests/small_packet_integration_test.cpp" -o "$out/small_packet_integration_test_${lazy}_$validate"
  "$out/small_packet_integration_test_${lazy}_$validate"
 done
done
# --vita-fast-decode-words: the word moves and the block copies against the loops they stand for.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -DTARGET_PC=1 \
  -I "$repo/platform/vita" -I "$out" -I "$repo/external/dusklight/extern/aurora/include" \
  "$repo/tests/decode_words_test.cpp" -o "$out/decode_words_test"
"$out/decode_words_test"
for planned in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTARGET_PC=1 -DTWV_VITA_PLANNED_FETCH=$planned -DTWV_VITA_FAST_FIXED_SCALE=1 -DTWV_VITA_ATTR_DISPATCH=1 \
    -I "$repo/platform/vita" -I "$out" -I "$repo/external/dusklight/extern/aurora/include" \
    "$repo/tests/vertex_stage_decode_test.cpp" -o "$out/vertex_stage_decode_test_$planned"
  "$out/vertex_stage_decode_test_$planned"
done
${CXX:-g++} -std=c++20 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -DTARGET_PC=1 -DTWV_VITA_PLANNED_FETCH=0 -DTWV_VITA_FAST_FIXED_SCALE=1 -DTWV_VITA_ATTR_DISPATCH=1 \
  -I "$repo/platform/vita" -I "$out" -I "$repo/external/dusklight/extern/aurora/include" \
  "$repo/tests/source_span_coverage_test.cpp" -o "$out/source_span_coverage_test"
"$out/source_span_coverage_test"
${CXX:-g++} -std=c++20 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -DTARGET_PC=1 -DTWV_VITA_FAST_FIXED_SCALE=1 -DTWV_VITA_ATTR_DISPATCH=1 \
  -I "$repo/platform/vita" -I "$out" -I "$repo/external/dusklight/extern/aurora/include" \
  "$repo/tests/attribute_stream_bounds_test.cpp" -o "$out/attribute_stream_bounds_test"
"$out/attribute_stream_bounds_test"
for test in compact_stream_write small_packet_policy; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTARGET_PC=1 -I "$repo/platform/vita" -I "$repo/external/dusklight/extern/aurora/include" \
    "$repo/tests/${test}_test.cpp" -o "$out/${test}_test"
  "$out/${test}_test"
done
python3 - "$repo/platform/vita/gfx_vgl/vertex.cpp" "$out/vertex_color_functions.inc" <<'PY'
from pathlib import Path
import sys
source=Path(sys.argv[1]).read_text()
readers=source[source.index('inline uint16_t rd16('):source.index('// Components of a non-colour attribute')]
colors=source[source.index('inline V4 fetch_color('):source.index('\nstruct Decoded {')]
Path(sys.argv[2]).write_text(readers+'\n'+colors)
PY
for lookup in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_COLOR_LOOKUP=$lookup -I "$repo/platform/vita" -I "$out" \
    "$repo/tests/vertex_color_test.cpp" -o "$out/vertex_color_test_$lookup"
  "$out/vertex_color_test_$lookup"
done
for words in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_WORD_COMPARE=$words -I "$repo/platform/vita" \
    "$repo/tests/exact_bytes_test.cpp" -o "$out/exact_bytes_test_$words"
  "$out/exact_bytes_test_$words"
  for ways in 2 4; do
    ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
      -DTWV_VITA_WORD_COMPARE=$words -DTWV_VITA_GEOMETRY_CACHE_WAYS=$ways \
      -I "$repo/platform/vita" "$repo/tests/geometry_cache_test.cpp" -o "$out/geometry_cache_test_${ways}_$words"
    "$out/geometry_cache_test_${ways}_$words"
  done
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_WORD_COMPARE=$words -I "$repo/platform/vita" \
    "$repo/tests/static_geometry_test.cpp" -o "$out/static_geometry_test_$words"
  "$out/static_geometry_test_$words"
done
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/light_plan_test.cpp" -o "$out/light_plan_test"
"$out/light_plan_test"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/fight_timeline_test.cpp" -o "$out/fight_timeline_test"
"$out/fight_timeline_test"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/cache_budget_test.cpp" -o "$out/cache_budget_test"
"$out/cache_budget_test"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/vertex_staging_test.cpp" -o "$out/vertex_staging_test"
"$out/vertex_staging_test"
# Compile actual SDK-facing sampler/upload/delete functions against a recording
# GL context, in both optimized and rollback modes. Test object state and ID
# lifetime, not a second implementation of the cache's lookup algorithm.
python3 - "$repo/platform/vita/gfx_vgl/gpu_api.cpp" "$out/texture_sampler_functions.inc" "$repo/tools" <<'PY'
from pathlib import Path
import sys
sys.path.insert(0,sys.argv[3])
from vgl_backend_source import exported,function
source=Path(sys.argv[1]).read_text()
sections=[source[source.index('GLenum wrap(int n) {'):source.index('\nvoid uniform4(',source.index('GLenum wrap(int n) {'))]]
for name in ('texture_write','texture_delete','texture_sampler'):
    sections.append(exported(function(source,name))+'\n')
Path(sys.argv[2]).write_text('\n'.join(sections))
PY
for cached in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_SAMPLER_CACHE=$cached -I "$repo/platform/vita" -I "$out" \
    "$repo/tests/texture_sampler_test.cpp" -o "$out/texture_sampler_test_$cached"
  "$out/texture_sampler_test_$cached"
done
# Per-unit sampler control and the actual draw body, with recording GL only.
python3 "$repo/tools/sampler_unit_test_fixture.py" --output-dir "$out/sampler-unit"
for cached in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_SAMPLER_CACHE=$cached -I "$repo/platform/vita" -I "$out/sampler-unit" \
    "$repo/tests/sampler_unit_test.cpp" -o "$out/sampler_unit_test_$cached"
  "$out/sampler_unit_test_$cached"
done
python3 "$repo/tools/sampler_unit_backend_fixture.py" --repo-root "$repo" --output-dir "$out/sampler-backend"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -DTARGET_PC=1 \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  -I "$out/sampler-backend" -I "$repo/external/dusklight/extern/aurora/include" \
  "$repo/tests/sampler_unit_backend_test.cpp" -o "$out/sampler_unit_backend_test"
"$out/sampler_unit_backend_test"

# Real pinned driver functions and all six native texture-binding loops.
# The setter copies descriptors in this host seam; native GXM/pixels remain unproved.
for version in candidate baseline; do
  sampler_fixture_flags=()
  if [[ "$version" == baseline ]]; then sampler_fixture_flags=(--baseline); fi
  python3 "$repo/tools/pinned_sampler_driver_fixture.py" \
    --archive "$work/deps/_archives/vitagl-7635e3ceb3c52e34ca2e51d2281628d6c756a35b.tar.gz" \
    --reservation-patch "$repo/patches/deps/vitagl/0001-sdk-managed-uniform-reservations.patch" \
    --output-dir "$out/sampler-driver-$version" "${sampler_fixture_flags[@]}"
done
for skip in 0 1; do
  sampler_error_flags=()
  if ((skip)); then sampler_error_flags=(-DSKIP_ERROR_HANDLING=1); fi
  for version in candidate baseline; do
    ${CXX:-g++} -std=c++17 -O1 -g -Wall -Wextra -Werror -Wno-parentheses \
      -fsanitize=address,undefined -fno-omit-frame-pointer "${sampler_error_flags[@]}" \
      -I "$out/sampler-driver-$version" "$repo/tests/pinned_sampler_driver_test.cpp" \
      -o "$out/sampler_driver_${version}_$skip"
  done
  "$out/sampler_driver_candidate_$skip"
  python3 - "$out/sampler_driver_baseline_$skip" "$skip" <<'PY'
import os,signal,subprocess,sys
for mode in ('--non-mip-only','--oom-only'):
    env=os.environ.copy()
    env['UBSAN_OPTIONS']='halt_on_error=1'
    result=subprocess.run([sys.argv[1],mode],capture_output=True,text=True,env=env)
    if mode=='--non-mip-only':
        assert result.returncode==-signal.SIGABRT,(mode,result.returncode,result.stderr)
        assert 'count_bits(capture.descriptor)==row.count' in result.stderr,result.stderr
        assert 'AddressSanitizer:' not in result.stderr and 'runtime error:' not in result.stderr,result.stderr
    else:
        assert result.returncode==1,(mode,result.returncode,result.stderr)
        assert "member access within null pointer of type 'struct sampler'" in result.stderr,result.stderr
    print('Expected original sampler rejection:',sys.argv[2],mode)
PY
done
python3 - "$repo/platform/vita/gfx_vgl/gpu_api.cpp" "$out/raster_submission_functions.inc" "$repo/tools" <<'PY'
from pathlib import Path
import sys
sys.path.insert(0,sys.argv[3])
from vgl_backend_source import exported,function
source=Path(sys.argv[1]).read_text()
start=source.index('GLenum factor(');end=source.index('\nGLenum wrap(',start)
parts=[source[start:end]]
parts.append(exported(function(source,'begin'))+'\n')
parts.append(exported(function(source,'clear'))+'\n')
Path(sys.argv[2]).write_text('\n'.join(parts))
PY
for cached in 0 1; do
  ${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DTWV_VITA_RASTER_CACHE=$cached -I "$repo/platform/vita" -I "$out" \
    "$repo/tests/raster_submission_test.cpp" -o "$out/raster_submission_test_$cached"
  "$out/raster_submission_test_$cached"
done
# G0: draw digest at the backend interface, GPU start-up options and capture schedule.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" -I "$work/deps/xxhash" \
  "$repo/tests/draw_digest_test.cpp" -o "$out/draw_digest_test"
"$out/draw_digest_test"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/gpu_options_test.cpp" -o "$out/gpu_options_test"
"$out/gpu_options_test"
# G1: GXM state mappings, memory bookkeeping and the GXP cache format.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" -I "$work/deps/xxhash" \
  "$repo/tests/gxm_state_test.cpp" -o "$out/gxm_state_test"
"$out/gxm_state_test"
# The compiled stages in one file: the same bytes, whatever happened to the file.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" -I "$work/deps/xxhash" \
  "$repo/tests/gxm_stage_pack_test.cpp" -o "$out/gxm_stage_pack_test"
"$out/gxm_stage_pack_test" "$out"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/decode_probe_test.cpp" -o "$out/decode_probe_test"
"$out/decode_probe_test"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/pipeline_fast_test.cpp" -o "$out/pipeline_fast_test"
"$out/pipeline_fast_test"
# GPU timing diagnostic: per-frame metrics from submit/notification/present/flip times.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/gxm_timing_test.cpp" -o "$out/gxm_timing_test"
"$out/gxm_timing_test"
# Shader compiler recovery: compile verdicts, the reload cap and forced reloads, real failures without a
# reload (off at three in a row, a newlib NULL among them), the private heap's sizes and receipt, the program retry back-off.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/shader_recovery_test.cpp" -o "$out/shader_recovery_test"
"$out/shader_recovery_test"
# The shader compiler's pool (--vita-shader-compiler-heap=pool): 720,000 requests, blocks whole and apart.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Wpedantic -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/compiler_pool_test.cpp" -o "$out/compiler_pool_test"
"$out/compiler_pool_test"
# The line shown while shaders compile: whole at the four render sizes, and nothing drawn outside.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Wpedantic -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/wait_note_test.cpp" -o "$out/wait_note_test"
"$out/wait_note_test"
# Vita fixed game ticks (patches/dusklight/0015) on the pinned game clock and Aurora's clock.
mkdir -p "$out/clock/src/dusk" "$out/clock/src/m_Do"
cp "$repo/external/dusklight/src/dusk/game_clock.cpp" "$repo/external/dusklight/src/dusk/game_clock.h" "$out/clock/src/dusk/"
cp "$repo/external/dusklight/src/m_Do/m_Do_main.cpp" "$out/clock/src/m_Do/"
patch -s -p1 -d "$out/clock" < "$repo/patches/dusklight/0015-vita-fixed-game-ticks.patch"
# 0019's game clock part (its m_Do_main.cpp part needs the earlier main-loop patches).
python3 - "$repo/patches/dusklight/0019-vita-frame-overlap-settle.patch" "$out/clock_0019.patch" <<'PY'
import re, sys
from pathlib import Path
parts = re.split(r'(?m)^(?=--- a/)', Path(sys.argv[1]).read_text())
keep = [p for p in parts if p.startswith('--- a/src/dusk/game_clock.cpp')]
assert len(keep) == 1
Path(sys.argv[2]).write_text(keep[0])
PY
patch -s -p1 -d "$out/clock" < "$out/clock_0019.patch"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -DTARGET_VITA=1 \
  -I "$out/clock/src" -I "$repo/external/dusklight/extern/aurora/include" \
  -I "$repo/external/dusklight/extern/aurora/lib" -I "$repo/tests/fake_sdl" \
  "$repo/tests/game_clock_test.cpp" "$repo/external/dusklight/extern/aurora/lib/time.cpp" -o "$out/game_clock_test"
"$out/game_clock_test"
# What the main loop waits for (patches/dusklight/0110): the game's own waits, clock and loop end.
python3 "$repo/tools/patched_game_files.py" "$repo" "$out/pacing" src/dusk/game_clock.cpp src/dusk/game_clock.h src/dusk/time.h \
  src/m_Do/m_Do_main.cpp libs/JSystem/src/JFramework/JFWDisplay.cpp > /dev/null
python3 "$repo/tools/tick_pacing_fixture.py" "$out" "$out/pacing"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -DTARGET_VITA=1 -DTARGET_PC=1 \
  -I "$out" -I "$out/pacing/src" -I "$repo/external/dusklight/extern/aurora/include" \
  -I "$repo/external/dusklight/extern/aurora/lib" -I "$repo/tests/fake_sdl" \
  "$repo/tests/tick_pacing_test.cpp" "$repo/external/dusklight/extern/aurora/lib/time.cpp" -o "$out/tick_pacing_test"
"$out/tick_pacing_test"
# Dusklight's OS side tables (patches/dusklight/0079, its OSMutex.cpp and stubs.cpp part; the JKernel
# call points need the game): the maps, lookups, clears and the new range erase and counts, taken
# from the patched files; with 0080, the thread tables' count and the join queue's erase.
mkdir -p "$out/os-sync/src/dusk"
cp "$repo/external/dusklight/src/dusk/OSMutex.cpp" "$repo/external/dusklight/src/dusk/stubs.cpp" "$out/os-sync/src/dusk/"
python3 - "$repo/patches/dusklight/0079-vita-free-os-side-tables.patch" "$out/os_sync.patch" <<'PY'
import re, sys
from pathlib import Path
parts = re.split(r'(?m)^(?=--- (?:a/|/dev/null))', Path(sys.argv[1]).read_text())
keep = [p for p in parts if re.match(r'--- \S+\n\+\+\+ b/src/dusk/(OSMutex\.cpp|stubs\.cpp|os_side_table\.hpp)\n', p)]
assert len(keep) == 3
Path(sys.argv[2]).write_text(''.join(keep))
PY
patch -s -p1 -d "$out/os-sync" < "$out/os_sync.patch"
python3 - "$out/os-sync/src/dusk/OSMutex.cpp" "$out/os-sync/src/dusk/stubs.cpp" "$out/os_sync_tables.inc" <<'PY'
from pathlib import Path
import sys
mutex=Path(sys.argv[1]).read_text();start=mutex.index('struct PCMutexData {')
end=mutex.index('// ============================================================================\n// C API functions',start)
queue=Path(sys.argv[2]).read_text();qstart=queue.index('// Side-table for native synchronization per OSMessageQueue')
qend=queue.index('void OSInitMessageQueue(',qstart)
assert 'OSForgetSyncObjects' in queue[qstart:qend] and 'ForgetMutexCondRange' in mutex[start:end]
Path(sys.argv[3]).write_text(mutex[start:end]+'\n'+queue[qstart:qend])
PY
# 0080: the thread tables' count and OSJoinThread's erase of a joined thread's join queue.
cp "$repo/external/dusklight/src/dusk/OSThread.cpp" "$out/os-sync/src/dusk/"
patch -s -p1 -d "$out/os-sync" < "$repo/patches/dusklight/0080-vita-count-os-thread-tables.patch"
python3 - "$out/os-sync/src/dusk/OSThread.cpp" "$out/os_thread_tables.inc" <<'PY'
from pathlib import Path
import sys
source=Path(sys.argv[1]).read_text();start=source.index('struct PCThreadData {')
end=source.index('// ============================================================================\n// Thread-local current thread pointer',start)
jstart=source.index('BOOL OSJoinThread(');jend=source.index('\n}\n',jstart)+3
assert 'OSCountThreadObjects' in source[start:end] and 'GetQueueCvMap().erase' in source[jstart:jend]
Path(sys.argv[2]).write_text(source[start:end]+'\n'+source[jstart:jend])
PY
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -pthread \
  -I "$out" -I "$out/os-sync/src" "$repo/tests/os_sync_tables_test.cpp" -o "$out/os_sync_tables_test"
"$out/os_sync_tables_test"
# Test-only scripted pad input (--vita-input-script).
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/input_script_test.cpp" -o "$out/input_script_test"
"$out/input_script_test"
# The map screens' pictures, drawn on the CPU (gfx_vgl/map_raster.hpp).
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/map_raster_test.cpp" -o "$out/map_raster_test"
"$out/map_raster_test"
# The minimap's kept path (--vita-fast-map-cache): the key, the marks, the kept picture and its
# colours on their own, then under the game's own map code (patches/dusklight/0090): the same
# pictures as a full redraw, whatever changes. The game's sources give warnings and use its own
# alignment rules, hence -w and the address sanitizer alone.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/map_cache_test.cpp" -o "$out/map_cache_test"
"$out/map_cache_test"
# map_pass.cpp itself: a copy, so that its "internal.hpp" is the stand-in in tests/fake_map_pass.
mkdir -p "$out/map-pass"
cp "$repo/platform/vita/gfx_vgl/map_pass.cpp" "$out/map-pass/"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/tests/fake_map_pass" -I "$repo/platform/vita" -I "$repo/platform/vita/gfx_vgl" \
  "$out/map-pass/map_pass.cpp" "$repo/tests/map_pass_test.cpp" -o "$out/map_pass_test"
"$out/map_pass_test"
python3 "$repo/tools/map_key_test_fixture.py" --output-dir "$out/map-key"
game="$repo/external/dusklight"
${CXX:-g++} -std=gnu++20 -O1 -g -w -fsigned-char -fno-access-control -fsanitize=address \
  -ffunction-sections -fdata-sections -Wl,--gc-sections \
  -DAURORA -DAURORA_ENABLE_GX -DAVOID_UB=1 -DDUSK_BUILDING_GAME=1 -DDUSK_HAS_FUNCHOOK=0 \
  -DDUSK_HAS_PREPATCH=0 -DMTX_USE_PS=1 -DPARTIAL_DEBUG=1 -DTARGET_PC=1 -DTARGET_VITA=1 -DVERSION=0 \
  -DWIDESCREEN_SUPPORT=1 -DDEBUG_DEFINED=0 -DNDEBUG=1 -DNDEBUG_DEFINED=1 \
  -I "$repo/platform/vita" -I "$game/include" -I "$game/assets/GZ2E01" -I "$game/libs/JSystem/include" \
  -I "$game/extern/aurora/include/dolphin" -I "$game/extern/aurora/include" -I "$game/sdk/include" \
  -I "$game/src" -I "$game/extern" -isystem "$work/deps/fmt/include" -isystem "$work/deps/tracy/public" \
  -isystem "$work/deps/json/include" \
  -include "$repo/platform/vita/compat/twv_prelude.h" -include "$game/include/dusk_pch.hpp" \
  "$out/map-key/src/d/d_map.cpp" "$out/map-key/src/d/d_map_path.cpp" "$out/map-key/src/d/d_map_path_dmap.cpp" \
  "$game/src/helpers/offset_ptr.cpp" "$repo/tests/map_key_test.cpp" -o "$out/map_key_test"
"$out/map_key_test"
# Front touch for the menu pointer: finger tracking and the drawn area it maps to.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/touch_test.cpp" -o "$out/touch_test"
"$out/touch_test" "$repo/platform/vita/gfx_vgl/backend.cpp"
# game.buttonPrompts=playstation: glyphs drawn in code as GX textures (patches/dusklight/0016).
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/platform/vita/ui/ps_glyphs.cpp" "$repo/tests/ps_glyphs_test.cpp" \
  "$repo/platform/vita/runtime/player_settings.cpp" -o "$out/ps_glyphs_test"
"$out/ps_glyphs_test"
# Main-thread actor profile: type slots, distance bins, top-N choice, receipt text, sampling.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/actor_profile_stats_test.cpp" -o "$out/actor_profile_stats_test"
"$out/actor_profile_stats_test"
# Save safety (patches/aurora/0011, docs/ARCHITECTURE.md): backups, the boot check and the
# Save import on real folders, and the real patched card with and without the port's hooks.
TWV_WORK="$work" bash "$repo/tools/save_safety_tests.sh" "$out/save-safety"
# Painter profile: section names, sampling phase, keyed detail tables, top-N choice, receipt text.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$repo/platform/vita" "$repo/tests/painter_profile_stats_test.cpp" -o "$out/painter_profile_stats_test"
"$out/painter_profile_stats_test"
# PADRead's kept SDL values (patches/aurora/0024, --vita-fast-pad): the patch's own memo code
# against a fake SDL pad whose state changes only at a pump.
python3 - "$repo/patches/aurora/0024-vita-fast-pad.patch" "$out/fast_pad_memo.inc" <<'PY'
from pathlib import Path
import sys
lines=Path(sys.argv[1]).read_text().split('\n')
start=lines.index('+constexpr int TWV_FAST_PAD_SWITCH = 9;');end=lines.index('+} // namespace',start)
assert all(l.startswith('+') for l in lines[start:end])
Path(sys.argv[2]).write_text('\n'.join(l[1:] for l in lines[start:end])+'\n')
PY
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I "$out" "$repo/tests/fast_pad_test.cpp" -o "$out/fast_pad_test"
"$out/fast_pad_test"
# The material diff's display list writes (patches/dusklight/0081, --vita-fast-gd-write): J3DGD.h's
# write helpers, taken from the patched header, write the same bytes fast and original.
mkdir -p "$out/gd-write/libs/JSystem/include/JSystem/J3DGraphBase"
cp "$repo/external/dusklight/libs/JSystem/include/JSystem/J3DGraphBase/J3DGD.h" \
  "$out/gd-write/libs/JSystem/include/JSystem/J3DGraphBase/"
python3 - "$repo/patches/dusklight/0081-vita-fast-gd-write.patch" "$out/gd_write.patch" <<'PY'
import re, sys
from pathlib import Path
parts = re.split(r'(?m)^(?=--- (?:a/|/dev/null))', Path(sys.argv[1]).read_text())
keep = [p for p in parts if re.match(r'--- \S+\n\+\+\+ b/libs/JSystem/include/JSystem/J3DGraphBase/J3DGD\.h\n', p)]
assert len(keep) == 1
Path(sys.argv[2]).write_text(''.join(keep))
PY
patch -s -p1 -d "$out/gd-write" < "$out/gd_write.patch"
python3 - "$out/gd-write/libs/JSystem/include/JSystem/J3DGraphBase/J3DGD.h" "$out/fast_gd_write.inc" <<'PY'
from pathlib import Path
import sys
source=Path(sys.argv[1]).read_text();start=source.index('#if TARGET_VITA')
end=source.index('inline void J3DGXCmd1f32ptr(',start)
assert 'twv_gd_write_be32' in source[start:end] and 'J3DGDWriteXFCmdHdr' in source[start:end]
Path(sys.argv[2]).write_text(source[start:end])
PY
for opt in O1 O2; do
  ${CXX:-g++} -std=c++20 -$opt -g -Wall -Wextra -Werror -fsanitize=address,undefined -DTARGET_VITA=1 \
    -I "$out" "$repo/tests/fast_gd_write_test.cpp" -o "$out/fast_gd_write_test_$opt"
  "$out/fast_gd_write_test_$opt"
done
# The material diff's kept lights and fog (patches/dusklight/0083, --vita-fast-gd-blocks): the
# patch's light loop and the kept blocks against the game's own encoders.
python3 - "$repo/external/dusklight/libs/JSystem/src/J3DGraphBase" \
  "$repo/patches/dusklight/0083-vita-fast-gd-blocks.patch" "$out" <<'PY'
from pathlib import Path
import sys
base,patch,out=Path(sys.argv[1]),Path(sys.argv[2]).read_text(),Path(sys.argv[3])
gd=(base/'J3DGD.cpp').read_text();tevs=(base/'J3DTevs.cpp').read_text()
def cut(text,start,end='\n}\n'):
    begin=text.index(start);return text[begin:text.index(end,begin)+len(end)]
joined=(base.parents[3]/'libs/dolphin/include/dolphin/gd/GDPixel.h').read_text().replace('\\\n',' ')
fogs='\n'.join(l for l in joined.split('\n') if l.startswith('#define BP_FOG_'))
(out/'gd_encoders.inc').write_text(''.join(cut(gd,'void J3DGDSetLight'+n+'(') for n in ('Attn','Color','Pos','Dir'))+
    fogs+'\n'+
    gd[gd.index('void J3DGDSetFog('):gd.index('\n}\n',gd.index('void J3DGDSetFogRangeAdj('))+3])
(out/'gd_light_load.inc').write_text(cut(tevs,'void J3DLightObj::load('))
lines=patch.split('\n');start=lines.index('+#include "runtime/fast_gd_blocks.hpp"')
end=lines.index('+#endif',start)
assert all(l.startswith('+') for l in lines[start:end])
(out/'gd_blocks.inc').write_text('\n'.join(l[1:] for l in lines[start:end])+'\n')
PY
for opt in O1 O2; do
  ${CXX:-g++} -std=c++20 -$opt -g -Wall -Wextra -Werror -fno-strict-aliasing -fsanitize=address,undefined \
    -DTARGET_VITA=1 -I "$out" -I "$repo/platform/vita" "$repo/tests/fast_gd_blocks_test.cpp" \
    -o "$out/fast_gd_blocks_test_$opt"
  "$out/fast_gd_blocks_test_$opt"
done
# The grass and flower blocks (patches/dusklight/0082, --vita-fast-leaves) against Dusklight's own
# vertex functions, cut from its sources: with the scalar matrix product and with the NEON one.
python3 - "$repo/external/dusklight/src/d/actor" "$out/leaves_original.inc" <<'PY'
from pathlib import Path
import sys
def cut(name, start):
    source=(Path(sys.argv[1])/name).read_text();begin=source.index(start)
    return source[begin:source.index('\n}\n',begin)+3]
Path(sys.argv[2]).write_text(
    cut('d_grass.inc','static void transform_positions(')+cut('d_grass.inc','static void blade_emit(')+
    cut('d_flower.inc','static void flower_emit('))
PY
${CC:-gcc} -O2 -g -ffp-contract=off -I "$repo/external/dusklight/extern/aurora/include" \
  -c "$repo/external/dusklight/extern/aurora/lib/dolphin/mtx/mtxvec.c" -o "$out/mtxvec.o"
for form in "" "-D__ARM_NEON=1 -I $repo/tests/fake_neon"; do
  # shellcheck disable=SC2086 # the form's options are separate words
  ${CXX:-g++} -std=c++20 -O2 -g -Wall -Wextra -Werror -ffp-contract=off -fsanitize=address,undefined $form \
    -I "$repo/platform/vita" -I "$repo/external/dusklight/include" \
    -I "$repo/external/dusklight/extern/aurora/include" -I "$out" \
    "$repo/tests/fast_leaves_test.cpp" "$out/mtxvec.o" -o "$out/fast_leaves_test"
  "$out/fast_leaves_test"
done
# The grass and flower updates and draws (patches/dusklight/0085 and 0082, --vita-fast-leaves-update and
# --vita-fast-leaves): the grass actor's own file with every patch that touches it, the game and the GX
# functions around it replaced.
leaves="$out/leaves_update"
game="$repo/external/dusklight"
leaves_flags="-O2 $(python3 "$repo/tools/patched_game_files.py" "$repo" "$leaves" \
  src/d/actor/d_{grass,flower}.inc src/dusk/game_clock.h include/d/d_{menu_window,vita_shadow_fast}.h src/d/d_drawlist.cpp \
  libs/JSystem/include/JSystem/J3DGraphBase/J3DPacket.h src/m_Do/m_Do_mtx.cpp include/m_Do/m_Do_mtx.h \
  extern/aurora/include/dolphin/gx/GX{Vert,Transform,Aurora}.h extern/aurora/lib/dolphin/mtx/mtx.c)"
for file in "$repo/tests/fast_leaves_update_test.cpp" "$leaves/src/m_Do/m_Do_mtx.cpp" \
  "$game/libs/JSystem/src/JMath/JMATrigonometric.cpp"; do
  # shellcheck disable=SC2086 # separate words
  ${CXX:-g++} -std=gnu++20 -fpermissive -include dolphin/types.h -include global.h -include tracy/Tracy.hpp \
    $leaves_flags -c "$file" -o "$leaves/$(basename "$file" .cpp).o" & started+=("$!")
done
# shellcheck disable=SC2086
${CC:-gcc} -Wno-implicit-function-declaration $leaves_flags \
  -c "$leaves/extern/aurora/lib/dolphin/mtx/mtx.c" -o "$leaves/mtx.o" & started+=("$!")
# shellcheck disable=SC2086
${CC:-gcc} $leaves_flags -c "$game/extern/aurora/lib/dolphin/mtx/mtxvec.c" -o "$leaves/mtxvec.o" & started+=("$!")
finish_jobs
${CXX:-g++} -no-pie -Wl,--gc-sections -Wl,--unresolved-symbols=ignore-all "$leaves"/*.o -o "$out/fast_leaves_update_test"
"$out/fast_leaves_update_test"
# The ground under a real shadow (patches/dusklight/0089, --vita-fast-hidden-shadow): the functions that
# collect and paint it, cut from the patched d_drawlist.cpp.
python3 - "$leaves/src/d/d_drawlist.cpp" "$out/hidden_shadow.inc" <<'PY'
import sys
from pathlib import Path
source = Path(sys.argv[1]).read_text()
def cut(start, end):
    at = source.index(start)
    return source[at:source.index(end, at)] + '\n'
Path(sys.argv[2]).write_text(cut('class ShdwDrawPoly_c ', 'void dDlst_window_c::') +
    cut('int dDlst_shadowPoly_c::set(', 'static J3DDrawBuffer* J3DDrawBuffer__create(') +
    cut('#if TARGET_VITA\nstatic void twvUseGround(', 'static void setkankyoShadow('))
PY
# shellcheck disable=SC2086 # separate words
${CXX:-g++} -std=gnu++20 -fpermissive -include dolphin/types.h -include global.h -include tracy/Tracy.hpp \
  $leaves_flags -fsanitize=address -I "$out" "$repo/tests/fast_hidden_shadow_test.cpp" -no-pie -Wl,--gc-sections \
  -Wl,--unresolved-symbols=ignore-all -o "$out/fast_hidden_shadow_test"
"$out/fast_hidden_shadow_test"
# The dark mist of the Palace of Twilight (patches/dusklight/0106, runtime/fast_mist.hpp, --vita-fast-mist):
# the game's own file, off, on and in verify, with the C++ form of the arithmetic and with the NEON one.
mist="$out/mist"
mist_flags="-O2 $(python3 "$repo/tools/patched_game_files.py" "$repo" "$mist" \
  src/d/d_kankyo_rain.cpp src/m_Do/m_Do_lib.cpp src/dusk/game_clock.h include/m_Do/m_Do_mtx.h \
  libs/JSystem/src/J3DGraphBase/J3DSys.cpp extern/aurora/include/dolphin/gx/GX{Vert,Transform}.h)"
for file in "$mist/src/m_Do/m_Do_lib.cpp" "$mist/libs/JSystem/src/J3DGraphBase/J3DSys.cpp" \
  "$game"/src/SSystem/SComponent/c_{xyz,lib}.cpp; do
  # shellcheck disable=SC2086 # separate words
  ${CXX:-g++} -std=gnu++20 -fpermissive -include dolphin/types.h -include global.h -include tracy/Tracy.hpp \
    $mist_flags -c "$file" -o "$mist/$(basename "$file" .cpp).o" & started+=("$!")
done
# shellcheck disable=SC2086
${CC:-gcc} $mist_flags -c "$game/extern/aurora/lib/dolphin/mtx/vec.c" -o "$mist/vec.o" & started+=("$!")
finish_jobs
for form in "" "-D__ARM_NEON=1 -I $repo/tests/fake_neon"; do
  # shellcheck disable=SC2086 # separate words
  ${CXX:-g++} -std=gnu++20 -fpermissive -include dolphin/types.h -include global.h -include tracy/Tracy.hpp \
    $mist_flags $form "$repo/tests/fast_mist_test.cpp" "$mist"/*.o "$leaves"/{mtx,mtxvec,m_Do_mtx,JMATrigonometric}.o \
    -no-pie -Wl,--gc-sections -Wl,--unresolved-symbols=ignore-all -o "$out/fast_mist_test"
  "$out/fast_mist_test"
done
# Particles (patches/dusklight/0108 and 0109, --vita-fast-particles): the game's own drawing of emitters of every
# kind, against one draw per particle. The places in the vertices are compared to the bit, so no fused arithmetic.
particles="$out/particles"
particles_flags="-O2 -ffp-contract=off -I $particles/libs/JSystem/src $(python3 "$repo/tools/patched_game_files.py" "$repo" "$particles" \
  libs/JSystem/{src,include/JSystem}/JParticle extern/aurora/include/dolphin/gx/GXVert.h)"
for file in "$repo/tests/fast_particles_test.cpp" "$game/libs/JSystem/src/JSupport/JSUList.cpp" \
  "$game/libs/JSystem/src/JParticle/JPAMath.cpp"; do
  # shellcheck disable=SC2086 # separate words
  ${CXX:-g++} -std=gnu++20 -fpermissive -include dolphin/types.h -include global.h -include tracy/Tracy.hpp \
    $particles_flags -c "$file" -o "$particles/$(basename "$file" .cpp).o" & started+=("$!")
done
finish_jobs
${CXX:-g++} -no-pie -Wl,--gc-sections -Wl,--unresolved-symbols=ignore-all "$particles"/*.o \
  "$leaves"/{mtx,mtxvec,JMATrigonometric}.o "$mist/vec.o" -o "$out/fast_particles_test"
"$out/fast_particles_test"
# The boxes that a terrain query is compared with (runtime/fast_bg_boxes.hpp, --vita-fast-bg-boxes), as
# the C++ form and as the NEON one.
for form in "" "-D__ARM_NEON -I $repo/tests/fake_neon"; do
  # shellcheck disable=SC2086 # separate words
  ${CXX:-g++} -std=c++20 -O2 -Wall -Wextra -Werror -Wno-psabi -Wno-unused-parameter -ffp-contract=off \
    -fsanitize=address,undefined $form -I "$repo/platform/vita" "$repo/tests/fast_bg_boxes_test.cpp" -o "$out/fast_bg_boxes_test"
  "$out/fast_bg_boxes_test"
done
# The game's terrain queries with both switches (patches/dusklight/0091 and 0092, --vita-fast-bg-boxes and
# --vita-fast-bg-prisms): its own collision files with every patch that touches them, on a made-up place.
ground="$out/ground"
ground_flags="-O2 -fsanitize=address -I $game/extern/borealis/include $(python3 "$repo/tools/patched_game_files.py" "$repo" "$ground" \
  src/d/d_bg_{s,s_acch,w,w_base,w_kcol}.cpp include/d/d_bg_{s,s_acch,w,w_base,w_kcol}.h include/d/d_vita_shadow_fast.h)"
for file in d_bg_{w,w_base,s_acch,s_chk,s_gnd_chk,s_lin_chk,s_roof_chk,s_spl_grp_chk,s_sph_chk,s_wtr_chk,s_poly_pass_chk} \
  d_bg_{s_grp_pass_chk,pc,plc}; do printf '#include "d/%s.cpp"\n' "$file"; done > "$ground/queries.cpp"
echo '#include "helpers/offset_ptr.cpp"' >> "$ground/queries.cpp"
for file in c_bg_{s_chk,s_gnd_chk,s_lin_chk,s_poly_info,w} c_m3d c_m3d_g_{aab,cir,cyl,lin,pla,sph,tri,vtx} c_m2d c_math c_xyz c_sxyz \
  c_angle c_lib; do printf '#include "SSystem/SComponent/%s.cpp"\n' "$file"; done > "$ground/geometry.cpp"
for file in "$repo/tests/fast_bg_queries_test.cpp" "$ground/queries.cpp" "$ground/geometry.cpp"; do
  # shellcheck disable=SC2086 # separate words
  ${CXX:-g++} -std=gnu++20 -fpermissive -include dolphin/types.h -include global.h -include tracy/Tracy.hpp \
    $ground_flags -c "$file" -o "$ground/$(basename "$file" .cpp).o" & started+=("$!")
done
# shellcheck disable=SC2086
${CC:-gcc} -Wno-implicit-function-declaration $ground_flags -c "$game/extern/aurora/lib/dolphin/mtx/vec.c" -o "$ground/vec.o" & started+=("$!")
finish_jobs
${CXX:-g++} -fsanitize=address -no-pie -Wl,--gc-sections -Wl,--unresolved-symbols=ignore-all "$ground"/*.o "$leaves/mtx.o" \
  "$leaves/mtxvec.o" "$leaves/m_Do_mtx.o" "$leaves/JMATrigonometric.o" -o "$out/fast_bg_queries_test"
"$out/fast_bg_queries_test"
# The game's models and lines, in its own files with every patch that touches them. What a game tick that
# nobody sees leaves out (runtime/kept_places.hpp): the skinned models' weighted matrices
# (patches/dusklight/0093, --vita-fast-hidden-weights; the mixes themselves are 0037, 0053 and 0096), and the
# ribbons of the ropes and the hair (patches/dusklight/0094, --vita-fast-hidden-lines). Then the joints
# (patches/dusklight/0095, --vita-fast-joints) and the matrix product and copy (patches/aurora/0022 and 0035),
# and the people whose joints are made when they are drawn (patches/dusklight/0097, --vita-fast-crowd).
hidden="$out/hidden"
game="$repo/external/dusklight"
hidden_flags="-O1 -ffp-contract=off -fsanitize=address,undefined -fno-sanitize=alignment,vptr,enum -D__ARM_NEON
  -I $game/extern/borealis/include $(python3 "$repo/tools/patched_game_files.py" "$repo" "$hidden" \
  src/m_Do/m_Do_ext.cpp include/m_Do/m_Do_ext.h src/dusk/game_clock.h libs/JSystem/src/J3DGraphAnimator \
  libs/JSystem/include/JSystem/J3DGraph{Animator,Base} extern/aurora/lib/dolphin/mtx)"
for file in "$repo"/tests/fast_{hidden_weights,hidden_lines,joints,crowd}_test.cpp "$hidden/src/m_Do/m_Do_ext.cpp" \
  "$hidden"/libs/JSystem/src/J3DGraphAnimator/J3D{MtxBuffer,Model,Joint,JointTree}.cpp \
  "$hidden"/extern/aurora/lib/dolphin/mtx/{mtx,mtxvec,vec,quat}.c "$game"/src/SSystem/SComponent/c_{xyz,math,m3d}.cpp \
  "$game"/libs/JSystem/src/{J3DGraphBase/J3DTransform,JMath/JMATrigonometric,JMath/JMath}.cpp; do
  name=$(basename "$file")
  # shellcheck disable=SC2086 # separate words
  ${CXX:-g++} -x c++ -std=gnu++20 -fpermissive -fno-access-control -include dolphin/types.h -include global.h \
    -include tracy/Tracy.hpp $hidden_flags -c "$file" -o "$hidden/${name%.*}.o" & started+=("$!")
done
finish_jobs
# Those files also name parts of the game that no test calls, hence the unresolved symbols.
(
  cd "$hidden"
  # shellcheck disable=SC2054 # the braces' commas
  link=(J3DTransform.o JMATrigonometric.o mtx.o mtxvec.o vec.o quat.o c_{xyz,math,m3d}.o
    -fsanitize=address,undefined -no-pie -Wl,--gc-sections -Wl,--unresolved-symbols=ignore-all)
  ${CXX:-g++} fast_hidden_weights_test.o J3D{MtxBuffer,Model}.o "${link[@]}" -o "$out/fast_hidden_weights_test"
  ${CXX:-g++} fast_hidden_lines_test.o m_Do_ext.o "${link[@]}" -o "$out/fast_hidden_lines_test"
  ${CXX:-g++} fast_joints_test.o m_Do_ext.o J3D{Joint,JointTree}.o JMath.o "${link[@]}" -o "$out/fast_joints_test"
  ${CXX:-g++} fast_crowd_test.o m_Do_ext.o J3D{MtxBuffer,Model,Joint,JointTree}.o JMath.o "${link[@]}" -o "$out/fast_crowd_test"
)
"$out/fast_hidden_weights_test" & started+=("$!")
"$out/fast_hidden_lines_test" & started+=("$!")
"$out/fast_joints_test" & started+=("$!")
"$out/fast_crowd_test" & started+=("$!")
finish_jobs
# The game's log on the memory card (patches/dusklight/0098): a line that comes back at every step is written a
# few times only. The game's own logging and collision files, with borealis' logger.
log="$out/log"
log_flags="-O1 -fsanitize=address,undefined -fno-sanitize=alignment,vptr -DFMT_HEADER_ONLY -isystem $work/deps/fmt/include
  -isystem $work/deps/cxxopts/include -I $game/src -I $game/extern/borealis/include $(python3 "$repo/tools/patched_game_files.py" \
  "$repo" "$log" src/dusk/logging.cpp src/SSystem/SComponent/c_{cc_d,math}.cpp)"
for file in "$repo/tests/log_repeats_test.cpp" "$log/src/dusk/logging.cpp" "$log"/src/SSystem/SComponent/c_{cc_d,math}.cpp \
  "$game"/src/SSystem/SComponent/c_{m3d_g_aab,xyz,m3d}.cpp "$game/extern/borealis/src/log.cpp"; do
  # shellcheck disable=SC2086 # separate words
  ${CXX:-g++} -std=gnu++20 -fpermissive -fno-access-control -include dolphin/types.h -include global.h \
    -include tracy/Tracy.hpp $log_flags -c "$file" -o "$log/$(basename "$file" .cpp).o" & started+=("$!")
done
finish_jobs
${CXX:-g++} -fsanitize=address,undefined -no-pie -Wl,--gc-sections -Wl,--unresolved-symbols=ignore-all "$log"/*.o \
  -o "$out/log_repeats_test"
"$out/log_repeats_test" "$out/log-folder"
# The sound mixer's lighter loops (audio/fast_mix.hpp, patches/dusklight/0099, --vita-fast-sound-mix) against the
# original ones: the game's own mixer, ADPCM decoder and reverb, on made-up sounds.
sound="$out/sound"
sound_flags="-O1 -ffp-contract=off -fsanitize=address,undefined -fno-sanitize=alignment,vptr,enum -D__ARM_NEON -DFMT_HEADER_ONLY
  -isystem $work/deps/fmt/include -isystem $work/deps/cxxopts/include -I $sound/sdl -I $sound/src -I $game/src
  -I $sound/libs/freeverb/include -I $sound/libs/freeverb/include/freeverb -I $game/extern/borealis/include
  $(python3 "$repo/tools/patched_game_files.py" "$repo" "$sound" src/dusk/audio/{DuskDsp,Adpcm}.{cpp,hpp} \
  src/dusk/audio/DuskAudioSystem.h libs/freeverb)"
mkdir -p "$sound/sdl/SDL3"
: > "$sound/sdl/SDL3/SDL_audio.h" # DuskDsp.hpp names it and uses nothing of it
for file in "$repo/tests/fast_sound_mix_test.cpp" "$sound/src/dusk/audio/Adpcm.cpp" "$sound"/libs/freeverb/*.cpp; do
  # shellcheck disable=SC2086 # separate words
  ${CXX:-g++} -std=gnu++20 -fpermissive -include dolphin/types.h -include global.h -include tracy/Tracy.hpp \
    $sound_flags -c "$file" -o "$sound/$(basename "$file" .cpp).o" & started+=("$!")
done
finish_jobs
${CXX:-g++} -fsanitize=address,undefined -no-pie -Wl,--gc-sections -Wl,--unresolved-symbols=ignore-all "$sound"/*.o \
  -o "$out/fast_sound_mix_test"
"$out/fast_sound_mix_test"
# The GX functions' commands with one move of the FIFO's write position (patches/aurora/0032, 0040): the same
# calls through Dusklight's sources and through the patched ones print the same bytes.
for side in original patched; do
  gx="$out/gx-$side/lib"
  mkdir -p "$gx/dolphin/gx" "$gx/gx" "$gx/gfx" "$out/gx-$side/include/dolphin/gx"
  cp "$repo/external/dusklight/extern/aurora/include/dolphin/gx/"GX{Tev,Vert,Aurora}.h "$out/gx-$side/include/dolphin/gx/"
  cp "$repo/external/dusklight/extern/aurora/lib/internal.hpp" "$repo/tests/fake_aurora/logging.hpp" "$gx/"
  cp "$repo/tests/fake_aurora/gx/gx.hpp" "$repo/external/dusklight/extern/aurora/lib/gx/fifo.hpp" "$gx/gx/"
  sed -n '/^struct GXLightObj_ {/,/^#endif/p' "$repo/external/dusklight/extern/aurora/lib/gx/gx.hpp" > "$gx/gx/light_object.inc"
  { echo '#pragma once'; echo '#include <algorithm>'; echo '#include <dolphin/gx.h>'
    echo 'namespace aurora::gfx {constexpr u32 InvalidTextureFormat = -1;}'
    sed -n '/^struct GXTexObj_ {/,/GXTlutObj too small/p' "$repo/external/dusklight/extern/aurora/lib/gfx/texture.hpp"
  } > "$gx/gfx/texture.hpp"
  for name in __gx.h gx.hpp GXVert.cpp GXTransform.cpp GXTexture.cpp GXTev.cpp GXLighting.cpp GXBump.cpp GXPixel.cpp \
      GXGeometry.cpp GXManage.cpp GXCull.cpp; do
    cp "$repo/external/dusklight/extern/aurora/lib/dolphin/gx/$name" "$gx/dolphin/gx/"
  done
done
python3 - "$repo/patches/aurora" "$out" <<'PY'
import re, subprocess, sys
from pathlib import Path
# Every Aurora patch's changes to these files, in order, for the patched side; the patches before
# 0032 only, for the other.
root = Path(sys.argv[2])
names = ('lib/dolphin/gx/', 'lib/gx/fifo.hpp', *('include/dolphin/gx/GX'+n+'.h' for n in ('Tev', 'Vert', 'Aurora')))
for patch in sorted(Path(sys.argv[1]).glob('*.patch')):
    parts = re.split(r'(?m)^(?=--- (?:a/|/dev/null))', patch.read_text())
    for side in ('original', 'patched'):
        base = root/('gx-'+side)
        if side == 'original' and patch.name >= '0032': continue
        keep = ''.join(p for p in parts if (m := re.match(r'--- \S+\n\+\+\+ b/(\S+)', p)) and
                       m.group(1).startswith(names) and (base/m.group(1)).exists())
        if keep: subprocess.run(['patch', '-s', '-p1', '-d', str(base)], input=keep, text=True, check=True)
PY
for side in original patched; do
  for name in GXVert GXTransform GXTev GXLighting GXBump GXPixel GXGeometry GXManage GXCull GXTexture; do
    ${CXX:-g++} -std=c++20 -O2 -g -DNDEBUG -DTARGET_PC=1 -DTARGET_VITA=1 -fno-strict-aliasing \
      -fsanitize=address,undefined -fno-sanitize=alignment -I "$out/gx-$side/include" \
      -I "$repo/external/dusklight/extern/aurora/include" -I "$repo/tests/fake_aurora" \
      -c "$out/gx-$side/lib/dolphin/gx/$name.cpp" -o "$out/gx-$side/$name.o" & started+=("$!")
  done
  finish_jobs
  ${CXX:-g++} -std=c++20 -O2 -g -DTARGET_PC=1 -DTWV_${side^^} -fsanitize=address,undefined -fno-sanitize=alignment \
    -I "$out/gx-$side/lib" -I "$repo/external/dusklight/extern/aurora/include" "$repo/tests/gx_commands_test.cpp" \
    "$out/gx-$side"/*.o -o "$out/gx_commands_$side"
  "$out/gx_commands_$side" > "$out/gx_commands_$side.bin"
done
cmp "$out/gx_commands_original.bin" "$out/gx_commands_patched.bin"
echo "gx_commands_test ok ($(stat -c %s "$out/gx_commands_patched.bin") bytes)"
# The HUD's TEV blocks written once per register (patches/dusklight/0086 and patches/aurora/0033,
# --vita-fast-hud): Dusklight's own J2D classes and the patched GX functions built above. Those classes
# also name parts of the game that no test calls, hence the unresolved symbols.
mkdir -p "$out/j2d/libs/JSystem/src/J2DGraph"
cp "$repo/external/dusklight/libs/JSystem/src/J2DGraph/"{J2DMatBlock,J2DTevs}.cpp "$out/j2d/libs/JSystem/src/J2DGraph/"
patch -s -p1 -d "$out/j2d" < "$repo/patches/dusklight/0086-vita-fast-hud.patch"
j2d=(-std=c++20 -O1 -g -w -DNDEBUG -DTARGET_PC=1 -DTARGET_VITA=1 -fno-strict-aliasing -fpermissive
  -fsanitize=address -I "$out/gx-patched/include" -I "$repo/external/dusklight/include" -I "$repo/external/dusklight/src"
  -I "$repo/external/dusklight/libs/JSystem/include" -I "$repo/external/dusklight/libs"
  -I "$repo/external/dusklight/extern/aurora/include" -I "$repo/external/dusklight/extern/aurora/include/dolphin")
for name in J2DMatBlock J2DTevs; do
  ${CXX:-g++} "${j2d[@]}" -c "$out/j2d/libs/JSystem/src/J2DGraph/$name.cpp" -o "$out/j2d/$name.o" & started+=("$!")
done
${CXX:-g++} "${j2d[@]}" -UNDEBUG -I "$out/gx-patched/lib" -c "$repo/tests/fast_hud_test.cpp" -o "$out/j2d/test.o" & started+=("$!")
finish_jobs
${CXX:-g++} -g -no-pie -fsanitize=address,undefined -Wl,--unresolved-symbols=ignore-all "$out"/j2d/*.o \
  "$out"/gx-patched/*.o -o "$out/fast_hud_test"
"$out/fast_hud_test"
# A group's matrices as one command (patches/dusklight/0088, patches/aurora/0034, --vita-fast-shape-mtx):
# the block's own arithmetic against Aurora's mtx.c, scalar and NEON, then J3D's matrix loading itself,
# through the patched GX functions built above.
mtx="$out/shape-mtx"
python3 "$repo/tools/patched_game_files.py" "$repo" "$mtx" libs/JSystem/src/J3DGraphBase \
  libs/JSystem/include/JSystem/J3DGraph{Base,Animator} extern/aurora/include > /dev/null
for name in mtx vec; do
  ${CC:-gcc} -O2 -g -w -ffp-contract=off -I "$repo/external/dusklight/extern/aurora/include" \
    -c "$repo/external/dusklight/extern/aurora/lib/dolphin/mtx/$name.c" -o "$mtx/$name.o" & started+=("$!")
done
j3d=(-std=c++20 -O1 -g -w -DNDEBUG -DTARGET_PC=1 -DTARGET_VITA=1 -DTWV_VITA_MATRIX_BLOCKS=1 -ffp-contract=off
  -fno-strict-aliasing -fpermissive -fsanitize=address,undefined -fno-sanitize=alignment,vptr
  -I "$repo/tests/fake_game" -I "$mtx/libs/JSystem/include" -I "$mtx/extern/aurora/include" -I "$mtx/extern/aurora/include/dolphin"
  -I "$repo/external/dusklight/include" -I "$repo/external/dusklight/src"
  -I "$repo/external/dusklight/libs/JSystem/include" -I "$repo/external/dusklight/libs" -I "$repo/platform/vita")
for name in "$mtx/libs/JSystem/src/J3DGraphBase/"{J3DShapeMtx,J3DGD,J3DTransform} \
    "$repo/external/dusklight/libs/JSystem/src/JMath/JMATrigonometric"; do
  ${CXX:-g++} "${j3d[@]}" -c "$name.cpp" -o "$mtx/$(basename "$name").o" & started+=("$!")
done
${CXX:-g++} "${j3d[@]}" -UNDEBUG -fno-access-control -I "$out/gx-patched/lib" \
  -c "$repo/tests/fast_shape_mtx_load_test.cpp" -o "$mtx/test.o" & started+=("$!")
finish_jobs
for form in "" "-D__ARM_NEON=1 -I $repo/tests/fake_neon"; do
  # shellcheck disable=SC2086 # separate words
  ${CXX:-g++} -std=c++20 -O2 -g -Wall -Wextra -Werror -ffp-contract=off -fsanitize=address,undefined $form \
    -I "$repo/platform/vita" -I "$repo/external/dusklight/extern/aurora/include" "$repo/tests/fast_shape_mtx_test.cpp" \
    "$mtx/mtx.o" "$mtx/vec.o" -o "$out/fast_shape_mtx_test"
  "$out/fast_shape_mtx_test"
done
${CXX:-g++} -g -no-pie -fsanitize=address,undefined -Wl,--unresolved-symbols=ignore-all "$mtx"/*.o \
  "$out"/gx-patched/*.o -o "$out/fast_shape_mtx_load_test"
"$out/fast_shape_mtx_load_test"
# The animation curves' key search (patches/dusklight/0087, --vita-fast-anim-keys): the patched
# J3DAnimation.cpp itself, at the Vita build's -O2 and at -O1 with the sanitizers.
mkdir -p "$out/anim/libs/JSystem/src/J3DGraphAnimator" "$out/anim/libs/JSystem/include/JSystem/J3DGraphAnimator"
for file in src/J3DGraphAnimator/J3DAnimation.cpp include/JSystem/J3DGraphAnimator/J3DAnimation.h; do
  cp "$repo/external/dusklight/libs/JSystem/$file" "$out/anim/libs/JSystem/$file"
done
patch -s -p1 -d "$out/anim" < "$repo/patches/dusklight/0087-vita-fast-anim-keys.patch"
for flags in "-O2" "-O1 -fsanitize=address"; do
  for file in "$out/anim/libs/JSystem/src/J3DGraphAnimator/J3DAnimation.cpp" "$repo/tests/fast_anim_keys_test.cpp"; do
    ${CXX:-g++} -std=c++20 $flags -g -w -DTARGET_PC=1 -DTARGET_VITA=1 -fno-strict-aliasing -fpermissive \
      -I "$out/anim/libs/JSystem/include" -I "$repo/external/dusklight/include" -I "$repo/external/dusklight/src" \
      -I "$repo/external/dusklight/libs/JSystem/include" -I "$repo/external/dusklight/libs" \
      -I "$repo/external/dusklight/extern/aurora/include" -I "$repo/external/dusklight/extern/aurora/include/dolphin" \
      -c "$file" -o "$out/anim/$(basename "$file" .cpp).o" & started+=("$!")
  done
  finish_jobs
  ${CXX:-g++} $flags -no-pie -Wl,--unresolved-symbols=ignore-all "$out"/anim/*.o -o "$out/fast_anim_keys_test"
  "$out/fast_anim_keys_test"
done
# The draw hand-over queue (gfx_vgl/submit_queue.hpp, --vita-gxm-submit-thread) on two real threads,
# with and without the thread sanitizer.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -pthread \
  -I "$repo/platform/vita" "$repo/tests/submit_queue_test.cpp" -o "$out/submit_queue_test"
"$out/submit_queue_test"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=thread -pthread \
  -I "$repo/platform/vita" "$repo/tests/submit_queue_test.cpp" -o "$out/submit_queue_test_tsan"
# ThreadSanitizer stops with "unexpected memory mapping" when the kernel randomises addresses over
# more bits than its shadow layout expects (GCC 13 on recent kernels): run this binary without
# address randomisation where setarch is allowed to (a container's default seccomp profile is not).
if setarch "$(uname -m)" -R true 2>/dev/null; then
  setarch "$(uname -m)" -R "$out/submit_queue_test_tsan"
else
  "$out/submit_queue_test_tsan"
fi
# The draw merge's hold (gfx_vgl/draw_merge.hpp, --vita-gxm-draw-merge): every quad and triangle
# reaches the backend once, in order, with its state and sampler-unit requests.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined   -I "$repo/platform/vita" "$repo/tests/draw_merge_test.cpp" -o "$out/draw_merge_test"
"$out/draw_merge_test"
# The register census (gfx_vgl/register_census.hpp): which register writes the next draw needed.
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined   -I "$repo/platform/vita" "$repo/tests/register_census_test.cpp" -o "$out/register_census_test"
"$out/register_census_test"
