#!/usr/bin/env python3
"""tests/texgen_all_test.cpp and tests/leaf_instances_test.cpp: the real code they run, and the shaders' texts as C++.

--output-dir DIR           what the tests take out of gfx_vgl/vertex.cpp and backend.cpp, unchanged
--texts IN --output OUT    the texts a test wrote, each a function
"""
import argparse
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# Enough of Cg for these texts. Every operation is on floats, in the order it is written.
PRELUDE = '''#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wunused-function"
namespace cg {
struct float2 {float x,y;};
struct float3 {
 float x,y,z;
 float3()=default;float3(float a,float b,float c):x(a),y(b),z(c) {}
 float3(float2 a,float b):x(a.x),y(a.y),z(b) {}
 float2 xy() const {return {x,y};}
};
struct float4 {
 float x,y,z,w;
 float4()=default;float4(float a,float b,float c,float d):x(a),y(b),z(c),w(d) {}
 float4(float3 a,float b):x(a.x),y(a.y),z(a.z),w(b) {}
 float4(float2 a,float b,float c):x(a.x),y(a.y),z(b),w(c) {}
 float2 xy() const {return {x,y};}
 float3 xyz() const {return {x,y,z};}
};
inline float dot(float3 a,float3 b) {return a.x*b.x+a.y*b.y+a.z*b.z;}
inline float dot(float4 a,float4 b) {return a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w;}
inline float3 operator*(float3 a,float3 b) {return {a.x*b.x,a.y*b.y,a.z*b.z};}
inline float3 operator/(float3 a,float b) {return {a.x/b,a.y/b,a.z/b};}
inline float clamp(float v,float a,float b) {return v<a?a:v>b?b:v;}
inline float3 clamp(float3 v,float a,float b) {return {clamp(v.x,a,b),clamp(v.y,a,b),clamp(v.z,a,b)};}
inline const float4* rows(const float* p) {return reinterpret_cast<const float4*>(p);}
}
struct In {cg::float3 position,normal;float pn_index;cg::float4 color[2];cg::float3 tc[8];cg::float4 inst_x,inst_y,inst_z,inst_color;};
struct Result {cg::float4 pos,color[2];cg::float3 tc[8];};
'''
UNIFORMS = {'proj_rows': 'projection'}


def extracted(out):
    source = (ROOT / 'platform/vita/gfx_vgl/vertex.cpp').read_text()

    def cut(first, last):
        start = source.index(first)
        return source[start:source.index(last, start)]
    parts = [cut('struct V3 {', 'inline uint16_t rd16('),
             cut('inline uint16_t rd16(', '} // namespace\n\nextern "C" int twv_vita_stream_decode_select'),
             cut('TwvVitaVertexLayout gpu_vertex_layout(', '// runtime/fast_painter.cpp: the start-up choice'),
             cut('static bool texgen_index_follows(', 'void* build_gpu_vertices('),
             cut('void gpu_vertex_uniforms(', '// Where each vertex lands on its target')]
    backend = (ROOT / 'platform/vita/gfx_vgl/backend.cpp').read_text()
    start = backend.index('static uint32_t instanced_pipeline(')
    (out / 'instanced_pipeline.inc').write_text(backend[start:backend.index('\n}\n', start) + 3])
    (out / 'texgen_all_vertex.inc').write_text('void configure_gpu_cache_dependencies(Pipeline&) noexcept;\n' + '\n'.join(parts))


def function(number, text):
    names = re.findall(r'(?:/\*G[23]\{\*/)|(?:/\*\}G[23]\*/)', text)
    assert not names, 'a text with marked sections'
    text = re.sub(r':[A-Z]+\d*(?=[;,)])', '', text)  # semantics
    head = text.index('Out main(')
    end = text.index(') {Out o;', head)
    arguments = []
    parameters = []
    for one in text[head + len('Out main('):end].split(','):
        uniform = re.fullmatch(r'uniform float4 (\w+)\[(\d+)\]', one)
        if uniform:
            parameters.append('const float4* ' + uniform[1])
            arguments.append('rows(s.%s)' % UNIFORMS.get(uniform[1], uniform[1]))
            continue
        plain = re.fullmatch(r'float[34]? (\w+)', one)
        assert plain, one
        parameters.append(one)
        numbered = re.fullmatch(r'(color|tc)(\d)', plain[1])
        arguments.append('in.%s[%s]' % (numbered[1], numbered[2]) if numbered else 'in.' + plain[1])
    text = text[:head] + 'Out shader(' + ','.join(parameters) + text[end:]
    text = re.sub(r'(?<![\w.])(\d+\.\d+(?:e-?\d+)?|\d+e-?\d+)', r'\1f', text)
    text = text.replace('.xyz', '.xyz()').replace('.rgb', '.xyz()').replace('.xy,', '.xy(),')
    text = re.sub(r'\.a\b', '.w', text)
    outputs = 'out.pos=o.pos;out.color[0]=o.color0;out.color[1]=o.color1;'
    outputs += ''.join('out.tc[%s]=o.tc%s;' % (tc, tc) for tc in re.findall(r'float3 tc(\d);', text))
    return ('namespace t%s {\nusing namespace cg;\n%svoid run(const In& in,const TwvVitaDrawState& s,Result& out) '
            '{const Out o=shader(%s);%s}\n}\n' % (number, text, ','.join(arguments), outputs))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--output-dir', type=Path)
    parser.add_argument('--texts', type=Path)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    if args.output_dir:
        extracted(args.output_dir)
        return
    texts = re.findall(r'^@@ (\d+)\n(.*?)(?=^@@ |\Z)', args.texts.read_text(), re.S | re.M)
    assert len(texts) > 100
    out = PRELUDE + ''.join(function(*t) for t in texts)
    out += 'void run(unsigned index,const In& in,const TwvVitaDrawState& s,Result& out) {\n switch(index) {\n'
    out += ''.join(' case %s:t%s::run(in,s,out);return;\n' % (n, n) for n, _ in texts) + ' default:std::abort();\n }\n}\n'
    args.output.write_text(out)
    print('%s: %d vertex shaders as C++' % (args.texts.stem, len(texts)))


if __name__ == '__main__':
    main()
