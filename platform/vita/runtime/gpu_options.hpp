#pragma once
// GPU backend, draw digest and frame capture start-up options (docs/PERFORMANCE.md).
// SDK-free parser used by main_vita.cpp; host-tested in tests/gpu_options_test.cpp.
//   --vita-gpu=vgl|gxm                      backend (default vgl)
//   --vita-gpu-digest=off|on|draws:A-B      per-frame draw digest; draws:A-B also
//                                           writes each draw's hash for frames A..B
//   --vita-capture=A-B/S                    PNG of frames A, A+S, ... <= B (max 48)
//   --vita-capture-match=on|off             also capture the first frame whose digest
//                                           is listed in capture_match.txt
// G2, GXM backend only (each default off):
//   --vita-gxm-primitives=on|off            native strips/fans and a quad index table
//   --vita-gxm-compact=off|on|colors        packed integer attributes; colors adds RGBA8 as U8N
//   --vita-gxm-resident=on|off              certified geometry (no 32-vertex floor) and static-list
//                                           indices in a CDRAM arena retired by frame fence
// GPU diagnostics, GXM backend only (default off; they do not change the picture):
//   --vita-gxm-gpu-timing=on|off            per-frame GPU time from scene notifications, and what
//                                           present waits for (gfx_gxm/gxm_timing.hpp)
//   --vita-gxm-gpu-split=N                  N = 2..8 scenes per frame at equal draw shares, with
//                                           depth stored and reloaded between them: per-scene GPU
//                                           time (implies the timing; costs the extra loads/stores)
//   --vita-gxm-submit-thread=off|on|verify  the GX worker hands each finished draw to a third thread
//                                           (third user core) that makes the GXM calls; every other
//                                           backend call waits for the queue to empty first. verify
//                                           waits for each draw (same queue and thread, no overlap)
//   --vita-gxm-draw-merge=off|on|verify     a quad or triangle-list draw whose state and sampler
//                                           requests equal the previous one's, byte for byte, and
//                                           whose vertices follow it directly joins that draw (one
//                                           backend call instead of two; gfx_vgl/draw_merge.hpp).
//                                           verify decides and counts but sends every draw on its own
//   --vita-gxm-draw-split=on|off            each draw's backend time split into its steps (vertex
//                                           fetch, state build, program variants, GXM state,
//                                           uniforms, textures, the draw call); several clock reads
//                                           per draw, so only for a run that measures the split
//   --vita-gxm-scale=100|75|67|50           render at 720x408, 640x368 or 480x272 and let the display
//                                           scale up: fill-bound or not (changes the picture)
// Track D (GXM only, default off; an addition the play profile accepts, not a choice replacing it):
//   --vita-gxm-uniform-reuse=on|off         reuse the last default-uniform reservation when the
//                                           programs and bytes are unchanged (G3 first step)
//   --vita-gxm-pipeline-memo=on|off         remember the last pipeline looked up and checked, with
//                                           copies that stay in cache (needs --vita-pipeline-fast)
// G3 (GXM only, default off; an addition like the above):
//   --vita-gxm-uniform-split=on|off|verify  lights, light masks and colour-channel registers in vertex
//                                           uniform buffer 1, uploaded only when they change; verify
//                                           also rebuilds every reused buffer and compares the bytes
//   --vita-gxm-fragment-split=on|off|verify the same for the fragment stage: TEV registers, konst
//                                           colours and fog in fragment uniform buffer 1
// GXM only, default off; an addition like the above:
//   --vita-gxm-uniform-direct=on|off|verify each draw's default uniforms written straight into the
//                                           reserved buffers at their offsets, only the vectors the
//                                           draw sets (no SDK call per uniform, no whole-buffer copy);
//                                           verify writes as before and compares every direct write
//   --vita-gxm-shared-scales=off|on         the power of two an integer attribute is multiplied by is a
//                                           uniform instead of a constant in the vertex shader's text,
//                                           so models that differ only by it share one shader
//   --vita-gxm-screen-copy=off|on           the screen as it was stays behind the item wheel, the menus
//                                           and an area change, at half size as on the GameCube, instead
//                                           of black; one copy per opening, none in the other frames
//   --vita-gxm-light-loop=off|on            the vertex shader goes through the lights in a loop: one shader
//                                           for any number of lights instead of one per number
//   --vita-gxm-texgen=fit|all               which materials have their texture coordinates computed by the
//                                           GPU: fit, those whose uniforms fit in vitaGL's 128 vectors; all,
//                                           also the lit ones with three texture matrices and more, and those
//                                           with the number of a matrix in each vertex (reflections on skinned
//                                           models), which the CPU computes vertex by vertex in every frame
//                                           otherwise
//   --vita-gxm-map-palette=off|on           the map pictures (the minimap, the map screens) stay 8-bit
//                                           textures, and the GPU looks up their colours, instead of being
//                                           coloured and written whole each time a colour changes (the
//                                           minimap's border pulses: in every frame)
//   --vita-gxm-leaf-instances=off|on        grass and flowers: one leaf is sent, and a matrix and a colour for
//                                           each of the others; the GPU draws it as many times (needs
//                                           --vita-fast-leaves=on)
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace twv::vita {
struct GpuOptions {
    static constexpr uint32_t CaptureLimit=48;
    bool backendSelected=false,digestSelected=false,captureSelected=false,matchSelected=false;
    int backend=0;  // 0 vgl, 1 gxm
    int digest=0;   // 0 off, 1 on, 2 draws
    uint32_t digestFirst=0,digestLast=0;
    uint32_t captureFirst=0,captureLast=0,captureStep=0;
    int captureMatch=0;
    bool primitivesSelected=false,compactSelected=false,residentSelected=false,timingSelected=false;
    bool splitSelected=false,scaleSelected=false,uniformReuseSelected=false,pipelineMemoSelected=false;
    bool uniformSplitSelected=false,fragmentSplitSelected=false,uniformDirectSelected=false,drawSplitSelected=false,
         submitThreadSelected=false,drawMergeSelected=false,sharedScalesSelected=false,screenCopySelected=false,
         lightLoopSelected=false,texgenSelected=false,mapPaletteSelected=false,leafInstancesSelected=false;
    uint32_t features=0; // TwvGpuFeature* bits (gfx_vgl/gpu_api.h)
    uint32_t splitScenes=0; // --vita-gxm-gpu-split
    static constexpr uint32_t FeaturePrimitives=1u,FeatureCompact=2u,FeatureCompactColors=4u,FeatureResident=8u,
        FeatureTiming=16u,FeatureSplit=32u,FeatureScale75=64u,FeatureScale67=128u,FeatureScale50=256u, // diagnostics
        FeatureUniformReuse=512u,FeaturePipelineMemo=1024u,FeatureUniformSplit=2048u,FeatureUniformSplitVerify=4096u,
        FeatureFragmentSplit=8192u,FeatureFragmentSplitVerify=16384u,FeatureUniformDirect=32768u,
        FeatureUniformDirectVerify=65536u,FeatureDrawSplit=131072u, // FeatureDrawSplit: diagnostic
        FeatureSubmitThread=262144u,FeatureSubmitVerify=524288u,
        FeatureDrawMerge=1048576u,FeatureDrawMergeVerify=2097152u,FeatureSharedScales=4194304u,
        FeatureScreenCopy=8388608u,FeatureLightLoop=16777216u,FeatureTexgenAll=33554432u,
        FeatureMapPalette=67108864u,FeatureLeafInstances=134217728u;
    // 0 not a GPU option, -1 invalid or repeated, 1 accepted.
    int consume(const char* token) noexcept {
        if(!token)return -1;
        if(const char* v=value(token,"--vita-gxm-uniform-split"))
            return split(v,uniformSplitSelected,FeatureUniformSplit,FeatureUniformSplitVerify);
        if(const char* v=value(token,"--vita-gxm-fragment-split"))
            return split(v,fragmentSplitSelected,FeatureFragmentSplit,FeatureFragmentSplitVerify);
        if(const char* v=value(token,"--vita-gxm-uniform-direct"))
            return split(v,uniformDirectSelected,FeatureUniformDirect,FeatureUniformDirectVerify);
        if(const char* v=value(token,"--vita-gxm-uniform-reuse"))return toggle(v,uniformReuseSelected,FeatureUniformReuse);
        if(const char* v=value(token,"--vita-gxm-pipeline-memo"))return toggle(v,pipelineMemoSelected,FeaturePipelineMemo);
        if(const char* v=value(token,"--vita-gxm-gpu-timing"))return toggle(v,timingSelected,FeatureTiming);
        if(const char* v=value(token,"--vita-gxm-draw-split"))return toggle(v,drawSplitSelected,FeatureDrawSplit);
        if(const char* v=value(token,"--vita-gxm-submit-thread"))
            return split(v,submitThreadSelected,FeatureSubmitThread,FeatureSubmitVerify);
        if(const char* v=value(token,"--vita-gxm-draw-merge"))
            return split(v,drawMergeSelected,FeatureDrawMerge,FeatureDrawMergeVerify);
        if(const char* v=value(token,"--vita-gxm-shared-scales"))return toggle(v,sharedScalesSelected,FeatureSharedScales);
        if(const char* v=value(token,"--vita-gxm-screen-copy"))return toggle(v,screenCopySelected,FeatureScreenCopy);
        if(const char* v=value(token,"--vita-gxm-light-loop"))return toggle(v,lightLoopSelected,FeatureLightLoop);
        if(const char* v=value(token,"--vita-gxm-map-palette"))return toggle(v,mapPaletteSelected,FeatureMapPalette);
        if(const char* v=value(token,"--vita-gxm-leaf-instances"))return toggle(v,leafInstancesSelected,FeatureLeafInstances);
        if(const char* v=value(token,"--vita-gxm-texgen")) {
            if(texgenSelected)return -1;
            if(std::strcmp(v,"all")==0)features|=FeatureTexgenAll;
            else if(std::strcmp(v,"fit")!=0)return -1;
            texgenSelected=true;return 1;
        }
        if(const char* v=value(token,"--vita-gxm-gpu-split")) {
            uint32_t n=0;const char* rest=nullptr;
            if(splitSelected || !number(v,n,rest) || *rest || n<2 || n>8)return -1;
            splitScenes=n;features|=FeatureSplit|FeatureTiming;splitSelected=true;return 1;
        }
        if(const char* v=value(token,"--vita-gxm-scale")) {
            if(scaleSelected)return -1;
            if(std::strcmp(v,"75")==0)features|=FeatureScale75;
            else if(std::strcmp(v,"67")==0)features|=FeatureScale67;
            else if(std::strcmp(v,"50")==0)features|=FeatureScale50;
            else if(std::strcmp(v,"100")!=0)return -1;
            scaleSelected=true;return 1;
        }
        if(const char* v=value(token,"--vita-gxm-primitives"))return toggle(v,primitivesSelected,FeaturePrimitives);
        if(const char* v=value(token,"--vita-gxm-resident"))return toggle(v,residentSelected,FeatureResident);
        if(const char* v=value(token,"--vita-gxm-compact")) {
            if(compactSelected)return -1;
            if(std::strcmp(v,"off")==0){}
            else if(std::strcmp(v,"on")==0)features|=FeatureCompact;
            else if(std::strcmp(v,"colors")==0)features|=FeatureCompact|FeatureCompactColors;
            else return -1;
            compactSelected=true;return 1;
        }
        if(const char* v=value(token,"--vita-gpu")) {
            if(backendSelected)return -1;
            if(std::strcmp(v,"vgl")==0)backend=0;
            else if(std::strcmp(v,"gxm")==0)backend=1;
            else return -1;
            backendSelected=true;return 1;
        }
        if(const char* v=value(token,"--vita-gpu-digest")) {
            if(digestSelected)return -1;
            if(std::strcmp(v,"off")==0)digest=0;
            else if(std::strcmp(v,"on")==0)digest=1;
            else if(std::strncmp(v,"draws:",6)==0) {
                uint32_t a=0,b=0;const char* rest=nullptr;
                if(!range(v+6,a,b,rest) || *rest || b-a>3600)return -1;
                digest=2;digestFirst=a;digestLast=b;
            } else return -1;
            digestSelected=true;return 1;
        }
        if(const char* v=value(token,"--vita-capture-match")) {
            if(matchSelected)return -1;
            if(std::strcmp(v,"on")==0)captureMatch=1;
            else if(std::strcmp(v,"off")==0)captureMatch=0;
            else return -1;
            matchSelected=true;return 1;
        }
        if(const char* v=value(token,"--vita-capture")) {
            if(captureSelected)return -1;
            uint32_t a=0,b=0,s=0;const char* rest=nullptr;
            if(!range(v,a,b,rest) || *rest!='/' || !number(rest+1,s,rest) || *rest || !s)return -1;
            if((b-a)/s+1>CaptureLimit)return -1;
            captureFirst=a;captureLast=b;captureStep=s;captureSelected=true;return 1;
        }
        return 0;
    }
    // Matching needs the digest and G2 features need the GXM backend; the caller reports
    // either as an invalid combination.
    bool consistent()const noexcept {return (!captureMatch || digest) && (!features || backend==1);}
    bool any()const noexcept {
        return backendSelected || digestSelected || captureSelected || matchSelected ||
               primitivesSelected || compactSelected || residentSelected || timingSelected || splitSelected ||
               scaleSelected || uniformReuseSelected || pipelineMemoSelected || uniformSplitSelected ||
               fragmentSplitSelected || uniformDirectSelected || drawSplitSelected || submitThreadSelected ||
               drawMergeSelected || sharedScalesSelected || screenCopySelected || lightLoopSelected ||
               texgenSelected || mapPaletteSelected || leafInstancesSelected;
    }
    // A backend or drawing-feature choice (main_vita.cpp's play profile then stays off). The
    // digest, captures and GPU diagnostics do not count.
    bool any_choice()const noexcept {
        return backendSelected || primitivesSelected || compactSelected || residentSelected;
    }
private:
    // on|off|verify (verify sets both bits).
    int split(const char* v,bool& selected,uint32_t bit,uint32_t verifyBit) noexcept {
        if(std::strcmp(v,"verify")!=0)return toggle(v,selected,bit);
        if(selected)return -1;
        features|=bit|verifyBit;selected=true;return 1;
    }
    int toggle(const char* v,bool& selected,uint32_t bit) noexcept {
        if(selected)return -1;
        if(std::strcmp(v,"on")==0)features|=bit;
        else if(std::strcmp(v,"off")!=0)return -1;
        selected=true;return 1;
    }
    // "name=value" -> value; anything else (including "name" alone or a longer name) -> null.
    static const char* value(const char* token,const char* name) noexcept {
        const size_t n=std::strlen(name);
        if(std::strncmp(token,name,n)!=0 || token[n]!='=')return nullptr;
        return token+n+1;
    }
    static bool number(const char* text,uint32_t& out,const char*& rest) noexcept {
        if(*text<'0' || *text>'9')return false;
        uint64_t v=0;
        while(*text>='0' && *text<='9') {v=v*10+uint64_t(*text-'0');if(v>1000000)return false;++text;}
        out=uint32_t(v);rest=text;return true;
    }
    static bool range(const char* text,uint32_t& a,uint32_t& b,const char*& rest) noexcept {
        if(!number(text,a,rest) || *rest!='-' || !number(rest+1,b,rest))return false;
        return a>=1 && b>=a;
    }
};
}
