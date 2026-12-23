// G0 start-up options (--vita-gpu, --vita-gpu-digest, --vita-capture, --vita-capture-match)
// and the capture schedule (frame index, digest match, limits).
#include "runtime/gpu_options.hpp"
#include "gfx_vgl/frame_capture.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

int main() {
    using twv::vita::GpuOptions;
    {
        GpuOptions o;
        assert(o.backend==0 && o.digest==0 && !o.captureStep && o.consistent());
        assert(o.consume("--vita-clocks=system")==0 && o.consume("--vita-gpux=vgl")==0 && o.consume("--vita-gpu")==0);
        assert(o.consume("--vita-gpu=gxm")==1 && o.backend==1);
        assert(o.consume("--vita-gpu=vgl")==-1); // once only
        assert(o.consume("--vita-gpu-digest=on")==1 && o.digest==1);
        assert(o.consume("--vita-capture=300-900/60")==1 && o.captureFirst==300 && o.captureLast==900 && o.captureStep==60);
        assert(o.consume("--vita-capture-match=on")==1 && o.captureMatch==1 && o.consistent());
    }
    {
        GpuOptions o;
        assert(o.consume("--vita-gpu=GXM")==-1 && o.consume("--vita-gpu=")==-1);
        assert(o.consume("--vita-gpu-digest=draws:10-20")==1 && o.digest==2 && o.digestFirst==10 && o.digestLast==20);
        for(const char* t:{"--vita-gpu-digest=draws:20-10","--vita-gpu-digest=draws:0-5","--vita-gpu-digest=draws:1-5000",
                           "--vita-gpu-digest=draws:5","--vita-gpu-digest=yes"})
            assert(GpuOptions{}.consume(t)==-1);
    }
    {
        for(const char* t:{"--vita-capture=300-900","--vita-capture=300-900/0","--vita-capture=1-1000/1",
                           "--vita-capture=900-300/10","--vita-capture=a-b/c","--vita-capture=1-2/3x"})
            assert(GpuOptions{}.consume(t)==-1);
        GpuOptions o;
        assert(o.consume("--vita-capture=1-48/1")==1);
        GpuOptions m;
        assert(m.consume("--vita-capture-match=on")==1 && !m.consistent()); // matching needs the digest
    }
    {
        // G2 features: GXM only, each once.
        GpuOptions o;
        assert(o.consume("--vita-gxm-primitives=on")==1 && o.consume("--vita-gxm-primitives=off")==-1);
        assert(o.consume("--vita-gxm-compact=colors")==1 && o.consume("--vita-gxm-resident=on")==1);
        assert(o.features==(GpuOptions::FeaturePrimitives|GpuOptions::FeatureCompact|GpuOptions::FeatureCompactColors|
                            GpuOptions::FeatureResident));
        assert(o.any() && !o.consistent()); // still vgl
        assert(o.consume("--vita-gpu=gxm")==1 && o.consistent());
        GpuOptions c;
        assert(c.consume("--vita-gxm-compact=on")==1 && c.features==GpuOptions::FeatureCompact);
        assert(GpuOptions{}.consume("--vita-gxm-compact=all")==-1 && GpuOptions{}.consume("--vita-gxm-resident=1")==-1);
        assert(!GpuOptions{}.any());
        // Play profile: a backend or drawing feature is a choice; digest, captures and GPU diagnostics are not.
        assert(c.any_choice() && !GpuOptions{}.any_choice());
        GpuOptions d;
        assert(d.consume("--vita-gpu-digest=on")==1 && d.consume("--vita-capture=1-2/1")==1 &&
               d.consume("--vita-gxm-gpu-timing=on")==1 && d.consume("--vita-gxm-scale=75")==1 && !d.any_choice());
        GpuOptions b;assert(b.consume("--vita-gpu=vgl")==1 && b.any_choice());
        // Uniform reuse: GXM only, once, an addition the play profile accepts (not a choice).
        GpuOptions u;
        assert(u.consume("--vita-gxm-uniform-reuse=on")==1 && u.features==GpuOptions::FeatureUniformReuse);
        assert(u.any() && !u.any_choice() && !u.consistent() && u.consume("--vita-gxm-uniform-reuse=off")==-1);
        assert(GpuOptions{}.consume("--vita-gxm-uniform-reuse=yes")==-1);
        // Pipeline memo: the same kind of addition, alongside the uniform reuse.
        assert(u.consume("--vita-gxm-pipeline-memo=on")==1 &&
               u.features==(GpuOptions::FeatureUniformReuse|GpuOptions::FeaturePipelineMemo));
        assert(!u.any_choice() && u.consume("--vita-gxm-pipeline-memo=on")==-1 && u.consume("--vita-gpu=gxm")==1 &&
               u.consistent());
        GpuOptions pm;assert(pm.consume("--vita-gxm-pipeline-memo=off")==1 && pm.features==0 && pm.any());
        assert(GpuOptions{}.consume("--vita-gxm-pipeline-memo")==0 && GpuOptions{}.consume("--vita-gxm-pipeline-memo=1")==-1);
        // G3 uniform split: GXM only, once, an addition (not a choice).
        GpuOptions g;
        assert(g.consume("--vita-gxm-uniform-split=on")==1 && g.features==GpuOptions::FeatureUniformSplit);
        assert(g.any() && !g.any_choice() && !g.consistent() && g.consume("--vita-gxm-uniform-split=off")==-1);
        assert(g.consume("--vita-gpu=gxm")==1 && g.consistent());
        assert(GpuOptions{}.consume("--vita-gxm-uniform-split=yes")==-1 && GpuOptions{}.consume("--vita-gxm-uniform-split")==0);
        GpuOptions gv;
        assert(gv.consume("--vita-gxm-uniform-split=verify")==1 &&
               gv.features==(GpuOptions::FeatureUniformSplit|GpuOptions::FeatureUniformSplitVerify));
        assert(gv.consume("--vita-gxm-uniform-split=on")==-1 && gv.consume("--vita-gxm-uniform-split=verify")==-1 &&
               !gv.any_choice() && gv.consume("--vita-gpu=gxm")==1 && gv.consistent());
        // G3 step 2, the fragment split: its own switch, so both steps can be measured apart.
        GpuOptions f;
        assert(f.consume("--vita-gxm-fragment-split=on")==1 && f.features==GpuOptions::FeatureFragmentSplit);
        assert(f.consume("--vita-gxm-uniform-split=verify")==1 && f.features==(GpuOptions::FeatureFragmentSplit|
               GpuOptions::FeatureUniformSplit|GpuOptions::FeatureUniformSplitVerify));
        assert(f.consume("--vita-gxm-fragment-split=off")==-1 && !f.any_choice() && !f.consistent() &&
               f.consume("--vita-gpu=gxm")==1 && f.consistent());
        GpuOptions fv;
        assert(fv.consume("--vita-gxm-fragment-split=verify")==1 &&
               fv.features==(GpuOptions::FeatureFragmentSplit|GpuOptions::FeatureFragmentSplitVerify) && fv.any());
        assert(GpuOptions{}.consume("--vita-gxm-fragment-split=yes")==-1 && GpuOptions{}.consume("--vita-gxm-fragment-split")==0);
        // Direct default-uniform writes: GXM only, once, an addition (not a choice); verify sets both bits.
        GpuOptions ud;
        assert(ud.consume("--vita-gxm-uniform-direct=on")==1 && ud.features==GpuOptions::FeatureUniformDirect);
        assert(ud.any() && !ud.any_choice() && !ud.consistent() && ud.consume("--vita-gxm-uniform-direct=off")==-1);
        assert(ud.consume("--vita-gxm-uniform-reuse=on")==1 && ud.consume("--vita-gpu=gxm")==1 && ud.consistent());
        GpuOptions uv;
        assert(uv.consume("--vita-gxm-uniform-direct=verify")==1 &&
               uv.features==(GpuOptions::FeatureUniformDirect|GpuOptions::FeatureUniformDirectVerify));
        GpuOptions uo;assert(uo.consume("--vita-gxm-uniform-direct=off")==1 && uo.features==0 && uo.any());
        assert(GpuOptions{}.consume("--vita-gxm-uniform-direct=yes")==-1 && GpuOptions{}.consume("--vita-gxm-uniform-direct")==0);
        // The submit thread: GXM only, once, never a renderer choice; verify sets both bits.
        GpuOptions st;
        assert(st.consume("--vita-gxm-submit-thread=on")==1 && st.features==GpuOptions::FeatureSubmitThread && st.any());
        assert(!st.any_choice() && !st.consistent() && st.consume("--vita-gxm-submit-thread=off")==-1);
        assert(st.consume("--vita-gpu=gxm")==1 && st.consistent());
        GpuOptions sv;
        assert(sv.consume("--vita-gxm-submit-thread=verify")==1 &&
               sv.features==(GpuOptions::FeatureSubmitThread|GpuOptions::FeatureSubmitVerify));
        GpuOptions so;assert(so.consume("--vita-gxm-submit-thread=off")==1 && so.features==0 && so.any());
        assert(GpuOptions{}.consume("--vita-gxm-submit-thread=yes")==-1 && GpuOptions{}.consume("--vita-gxm-submit-thread")==0);
        // The draw merge: GXM only, once, never a renderer choice; verify sets both bits.
        GpuOptions dm;
        assert(dm.consume("--vita-gxm-draw-merge=on")==1 && dm.features==GpuOptions::FeatureDrawMerge && dm.any());
        assert(!dm.any_choice() && !dm.consistent() && dm.consume("--vita-gxm-draw-merge=off")==-1);
        assert(dm.consume("--vita-gpu=gxm")==1 && dm.consistent());
        GpuOptions dv;
        assert(dv.consume("--vita-gxm-draw-merge=verify")==1 &&
               dv.features==(GpuOptions::FeatureDrawMerge|GpuOptions::FeatureDrawMergeVerify));
        GpuOptions dn;assert(dn.consume("--vita-gxm-draw-merge=off")==1 && dn.features==0 && dn.any());
        assert(GpuOptions{}.consume("--vita-gxm-draw-merge=yes")==-1 && GpuOptions{}.consume("--vita-gxm-draw-merge")==0);
        // Shared scales: GXM only, once, never a renderer choice; there is nothing to verify at run time.
        GpuOptions ss;
        assert(ss.consume("--vita-gxm-shared-scales=on")==1 && ss.features==GpuOptions::FeatureSharedScales && ss.any());
        assert(!ss.any_choice() && !ss.consistent() && ss.consume("--vita-gxm-shared-scales=off")==-1);
        assert(ss.consume("--vita-gpu=gxm")==1 && ss.consistent());
        GpuOptions sn;assert(sn.consume("--vita-gxm-shared-scales=off")==1 && sn.features==0 && sn.any());
        assert(GpuOptions{}.consume("--vita-gxm-shared-scales=verify")==-1 && GpuOptions{}.consume("--vita-gxm-shared-scales")==0);
        // The kept screen: GXM only, once, never a renderer choice.
        GpuOptions sc;
        assert(sc.consume("--vita-gxm-screen-copy=on")==1 && sc.features==GpuOptions::FeatureScreenCopy && sc.any());
        assert(!sc.any_choice() && !sc.consistent() && sc.consume("--vita-gxm-screen-copy=off")==-1);
        assert(sc.consume("--vita-gpu=gxm")==1 && sc.consistent());
        GpuOptions cn;assert(cn.consume("--vita-gxm-screen-copy=off")==1 && cn.features==0 && cn.any());
        assert(GpuOptions{}.consume("--vita-gxm-screen-copy=verify")==-1 && GpuOptions{}.consume("--vita-gxm-screen-copy")==0);
        GpuOptions ll;assert(ll.consume("--vita-gxm-light-loop=on")==1 && ll.features==GpuOptions::FeatureLightLoop && ll.any());
        assert(!ll.any_choice() && !ll.consistent() && ll.consume("--vita-gxm-light-loop=off")==-1);
        assert(GpuOptions{}.consume("--vita-gxm-light-loop=verify")==-1);
        GpuOptions mp;assert(mp.consume("--vita-gxm-map-palette=on")==1 && mp.features==GpuOptions::FeatureMapPalette && mp.any());
        assert(!mp.any_choice() && !mp.consistent() && mp.consume("--vita-gxm-map-palette=off")==-1);
        assert(mp.consume("--vita-gpu=gxm")==1 && mp.consistent());
        assert(GpuOptions{}.consume("--vita-gxm-map-palette=verify")==-1 && GpuOptions{}.consume("--vita-gxm-map-palette")==0);
        GpuOptions li;assert(li.consume("--vita-gxm-leaf-instances=on")==1 && li.features==GpuOptions::FeatureLeafInstances && li.any());
        assert(!li.any_choice() && !li.consistent() && li.consume("--vita-gxm-leaf-instances=off")==-1);
        assert(li.consume("--vita-gpu=gxm")==1 && li.consistent());
        assert(GpuOptions{}.consume("--vita-gxm-leaf-instances=verify")==-1 && GpuOptions{}.consume("--vita-gxm-leaf-instances")==0);
        GpuOptions tg;assert(tg.consume("--vita-gxm-texgen=all")==1 && tg.features==GpuOptions::FeatureTexgenAll && tg.any());
        assert(!tg.any_choice() && !tg.consistent() && tg.consume("--vita-gxm-texgen=fit")==-1);
        assert(tg.consume("--vita-gpu=gxm")==1 && tg.consistent());
        GpuOptions tf;assert(tf.consume("--vita-gxm-texgen=fit")==1 && tf.features==0 && tf.any());
        assert(GpuOptions{}.consume("--vita-gxm-texgen=on")==-1 && GpuOptions{}.consume("--vita-gxm-texgen")==0);
        // The draw split is a diagnostic: GXM only, once, never a choice.
        GpuOptions ds;
        assert(ds.consume("--vita-gxm-draw-split=on")==1 && ds.features==GpuOptions::FeatureDrawSplit && ds.any());
        assert(!ds.any_choice() && !ds.consistent() && ds.consume("--vita-gxm-draw-split=on")==-1);
        assert(ds.consume("--vita-gpu=gxm")==1 && ds.consistent());
        assert(GpuOptions{}.consume("--vita-gxm-draw-split=verify")==-1 && GpuOptions{}.consume("--vita-gxm-draw-split")==0);
    }
    {
        // GPU diagnostics: GXM only, once.
        GpuOptions o;
        assert(o.consume("--vita-gxm-gpu-timing=on")==1 && o.features==GpuOptions::FeatureTiming && o.any());
        assert(!o.consistent() && o.consume("--vita-gxm-gpu-timing=off")==-1);
        assert(o.consume("--vita-gpu=gxm")==1 && o.consistent());
        GpuOptions off;assert(off.consume("--vita-gxm-gpu-timing=off")==1 && off.features==0 && off.any() && off.consistent());
        assert(GpuOptions{}.consume("--vita-gxm-gpu-timing=yes")==-1 && GpuOptions{}.consume("--vita-gxm-gpu-timing")==0);
        // The split implies the timing; 2..8 scenes, once.
        GpuOptions s;
        assert(s.consume("--vita-gxm-gpu-split=4")==1 && s.splitScenes==4 &&
               s.features==(GpuOptions::FeatureSplit|GpuOptions::FeatureTiming) && !s.consistent());
        assert(s.consume("--vita-gxm-gpu-split=4")==-1 && s.consume("--vita-gpu=gxm")==1 && s.consistent());
        for(const char* t:{"--vita-gxm-gpu-split=1","--vita-gxm-gpu-split=9","--vita-gxm-gpu-split=4x",
                           "--vita-gxm-gpu-split=","--vita-gxm-gpu-split=-2"})
            assert(GpuOptions{}.consume(t)==-1);
        assert(GpuOptions{}.consume("--vita-gxm-gpu-split=8")==1);
        // Render scale: one of four sizes, once, GXM only.
        GpuOptions r;
        assert(r.consume("--vita-gxm-scale=75")==1 && r.features==GpuOptions::FeatureScale75 && !r.consistent());
        assert(r.consume("--vita-gxm-scale=50")==-1 && r.consume("--vita-gpu=gxm")==1 && r.consistent());
        GpuOptions full;assert(full.consume("--vita-gxm-scale=100")==1 && full.features==0 && full.any());
        assert(GpuOptions{}.consume("--vita-gxm-scale=67")==1 && GpuOptions{}.consume("--vita-gxm-scale=60")==-1);
    }
    {
        twv::gpu::CaptureSchedule s;s.first=10;s.last=30;s.step=10;
        assert(s.active() && !s.wants(9,0) && s.wants(10,0) && !s.wants(15,0) && s.wants(20,0) && s.wants(30,0) && !s.wants(40,0));
        assert(s.load_match("# comment\r\n00000000000000aa\r\n\n00000000000000BB\n")==false);
        assert(s.load_match("# comment\r\n00000000000000aa\r\n\n00000000000000bb\n") && s.match.size()==2);
        assert(!s.wants(41,0x99) && s.wants(42,0xaa) && !s.wants(43,0xaa)); // once per listed digest
        assert(s.wants(44,0xbb) && s.taken==5);
        assert(!s.load_match("0123") && !s.load_match("00000000000000aaa\n") && s.match.empty() && s.matched.empty());
        twv::gpu::CaptureSchedule many;many.first=1;many.last=1000;many.step=1;
        unsigned taken=0;for(uint32_t f=1;f<=1000;++f)taken+=many.wants(f,0);
        assert(taken==twv::gpu::CaptureSchedule::CaptureLimit);
        char name[96];twv::gpu::capture_name(name,sizeof name,"root",42,0xabcULL);
        assert(std::strcmp(name,"root/f000042-0000000000000abc.png")==0);
    }
    std::printf("gpu_options_test: backend/digest/capture parsing, repeats, ranges and capture schedule passed\n");
}
