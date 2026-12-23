#include "internal.hpp"
#include "gfx/texture_convert.hpp"
#include "gfx/texture_replacement.hpp"
#include "gfx/tex_palette_conv.hpp"
#include "gx/texture.hpp"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <unordered_set>
#include "runtime/telemetry.hpp"
#include "bundle_options.h"
#include "texture_upload.hpp"
#include "texture_upload_api.h"
#include "texture_conversion_cache.hpp"

namespace aurora::webgpu {
bool g_textureComponentSwizzleSupported=false;
bool g_bcTexturesSupported=false;
}
namespace twv::vgl {
static TextureConversionCache conversionCache;
static bool relieving=false;
// Frames ended (texture_memory_frame, at each frame end once the GX worker has finished the frame),
// read by the worker's allocations below.
static std::atomic<uint32_t> framesEnded{0};
// The first pool relief in each window of ReliefReceiptFrames frames writes the memory receipts
// (texture_memory_frame opens the next window): what a relief freed, and whether the texture fitted.
static std::atomic<bool> reliefReceiptDue{true};
constexpr uint32_t ReliefReceiptFrames=300;
// The frame of the last relief (the thread that makes textures only), shared by every call site.
static uint32_t reliefFrame=UINT32_MAX;
// GXM texture pool full: Aurora drops the textures only its caches still hold (earlier stages:
// not bound in the last two frames), which frees their pool memory, then the allocation is tried
// once more (patches/aurora/0010). Without this the pool stayed full of earlier stages' textures.
// One relief per frame at most: a second one in the same frame would find nothing more to drop (only
// textures made since, all in use), so a later allocation that does not fit fails at once.
// A texture that still gets no storage is drawn as the missing texture until Aurora makes it again
// (patches/aurora/0029, storage_missing below).
template<class Allocate> uint32_t allocate_or_relieve(Allocate allocate,uint32_t w,uint32_t h,uint32_t mips) {
    uint32_t id=allocate();
    if(id)return id;
    const uint32_t frame=framesEnded.load(std::memory_order_relaxed);
    if(reliefFrame==frame) {
        count("texture_pool_relief_skipped");
        return 0;
    }
    reliefFrame=frame;
    relieving=true;
    aurora::gx::texture::release_idle(2);
    relieving=false;
    count("texture_pool_relief");
    id=allocate();
    if(!id)count("texture_pool_relief_failed");
    if(reliefReceiptDue.exchange(false,std::memory_order_relaxed)) {
        char tag[64];
        std::snprintf(tag,sizeof tag,"relief request=%ux%u/%u result=%s",w,h,mips,id?"placed":"failed");
        texture_memory(tag);
    }
    return id;
}
uint32_t allocate_storage(uint32_t w,uint32_t h,uint32_t mips) noexcept {
    return allocate_or_relieve([&]{return twv_vgl_texture(w,h,mips);},w,h,mips);
}
uint32_t allocate_indexed(uint32_t texture,uint32_t w,uint32_t h,const uint8_t* indices,const void* colours) noexcept {
    return allocate_or_relieve([&]{return twv_vgl_texture_indexed(texture,w,h,indices,colours);},w,h,1);
}
uint32_t allocate_screen_copy() noexcept {
    uint32_t w=0,h=0;
    return allocate_or_relieve([&]{return twv_vgl_screen_copy(&w,&h);},0,0,1);
}
Texture::Texture(uint32_t w,uint32_t h,uint32_t mips,uint32_t format,bool deferred)
 :TextureRef({}, {}, {}, wgpu::Extent3D{w,h,1},wgpu::TextureFormat::RGBA8Unorm,mips,format) {
    deferredUpload=deferred;
    if(!deferred) {
        gpu=allocate_storage(w,h,mips);
        if(!gpu) {storageFailed=true;count("texture_allocation_failure");}
    }
}
Texture::~Texture() {
    // Serialized resource teardown also ends the tiny conversion-cache lifetime.
    // This covers room resource unloading without guessing a stage transition.
    // Not during a pool relief: the upload that asked for it may be reading a cached conversion.
    if(!relieving)conversionCache.clear();
    twv_vgl_texture_delete(gpu);
}
void upload(Texture& texture,aurora::ArrayRef<uint8_t> source) {
    const bool optimized=twv_vita_bundle_feature(TWV_BUNDLE_TEXTURE_UPLOAD)!=0;
    size_t required=0;
    if(!rgba_chain_size(texture.size.width,texture.size.height,texture.mipCount,required)||required>UINT32_MAX) {
        count("truncated_texture_upload");return;
    }
    const size_t sourceBytes=aurora::gx::texture::texture_source_size(texture.gxFormat,
        texture.size.width,texture.size.height,texture.mipCount);
    if(!sourceBytes||!source.data()||source.size()<sourceBytes) {
        count("truncated_texture_upload");return;
    }
    if(optimized) {
        const size_t budget=twv_vgl_texture_cache_budget(uint32_t(conversionCache.used()));
        if(conversionCache.used()>budget)conversionCache.clear();
    }
    size_t size=0;
    bool arbitrary=false;
    const uint8_t* data=optimized?conversionCache.find(texture.gxFormat,texture.size.width,
        texture.size.height,texture.mipCount,source.data(),sourceBytes,arbitrary,size):nullptr;
    aurora::gfx::ConvertedTexture converted{};
    if(data) count("texture_conversion_cache_hit");
    else {
    converted=aurora::gfx::convert_texture(texture.gxFormat,texture.size.width,
                         texture.size.height,texture.mipCount,source);
    data=converted.data.empty()?source.data():converted.data.data();
    size=converted.data.empty()?source.size():converted.data.size();
    if(converted.format!=wgpu::TextureFormat::RGBA8Unorm) {
        count("unsupported_texture_format");return;
    }
    arbitrary=converted.hasArbitraryMips;
    count("texture_conversion_reference");
    // Only cache actual conversions; direct RGBA8 has no decode cost to save.
    if(optimized&&!converted.data.empty()&&size>=required) {
        const auto budget=twv_vgl_texture_cache_budget(uint32_t(conversionCache.used()));
        conversionCache.put(texture.gxFormat,texture.size.width,texture.size.height,
            texture.mipCount,source.data(),sourceBytes,data,required,arbitrary,budget);
    }
    }
    if(!complete_rgba_chain(texture.size.width,texture.size.height,texture.mipCount,data,size)) {
        count("truncated_texture_upload");return;
    }
    texture.hasArbitraryMips=arbitrary;
    if(!texture.gpu&&optimized&&texture.deferredUpload) {
        texture.gpu=allocate_or_relieve([&]{return twv_vgl_texture_static_rgba(texture.size.width,
            texture.size.height,texture.mipCount,data,size);},texture.size.width,texture.size.height,texture.mipCount);
        if(texture.gpu) {
            texture.deferredUpload=false;texture.storageFailed=false;
            count("texture_static_direct_upload");count("textures_uploaded");
            count("texture_upload_bytes",uint32_t(required));return;
        }
    }
    if(!texture.gpu)texture.gpu=allocate_storage(texture.size.width,texture.size.height,texture.mipCount);
    texture.deferredUpload=false;
    if(!texture.gpu){texture.storageFailed=true;count("texture_allocation_failure");return;}
    texture.storageFailed=false;
    size_t offset=0;
    for(uint32_t level=0;level<texture.mipCount;++level) {
        const uint32_t w=std::max(texture.size.width>>level,1u), h=std::max(texture.size.height>>level,1u);
        const size_t bytes=size_t(w)*h*4;
        if(offset>size||bytes>size-offset) {count("truncated_texture_upload");return;}
        twv_vgl_texture_write(texture.gpu,level,w,h,data+offset); offset+=bytes;
    }
    count("textures_uploaded"); count("texture_upload_bytes",uint32_t(offset));
}
}
extern "C" void twv_vgl_texture_conversion_cache_clear(void) {
    twv::vgl::conversionCache.clear();
}

// --- Memory receipts at area changes ---
// The GXM backend's pool (gfx_gxm/gxm_backend.cpp); absent in builds without it, 0 when vitaGL draws.
extern "C" int twv_gxm_texture_pool(TwvGxmTexturePool*) __attribute__((weak));
extern "C" uint32_t twv_gxm_texture_bytes(uint32_t) __attribute__((weak));
namespace twv::vgl {
namespace {
// runtime/area_probe.cpp (game thread, during the game step) -> texture_memory_frame (the frame
// end, once the GX worker has finished the frame): a new area started.
std::atomic<uint32_t> areaChanges{0};
std::atomic<uint32_t> areaOpen{0}; // the last of them whose place is there
uint32_t areaSeen=0,settleFrames=0;
// After a change, one more set of receipts once the new area has been drawn for a while.
constexpr uint32_t SettleFrames=300;
uint64_t pool_bytes(const Texture& t) {
    if(!t.gpu)return 0;
    if(twv_gxm_texture_bytes)if(const uint32_t bytes=twv_gxm_texture_bytes(t.gpu))return bytes;
    size_t size=0; // vitaGL: the RGBA chain the texture was created with
    return rgba_chain_size(t.size.width,t.size.height,t.mipCount,size)?size:0;
}
struct Holder {uint32_t entries=0,textures=0,noStorage=0;uint64_t bytes=0;};
struct Census {
    static constexpr unsigned Count=aurora::gx::texture::HolderCount;
    std::unordered_set<const Texture*> seen[Count+1]; // [Count]: any holder
    Holder holders[Count+1];
    std::map<std::pair<uint32_t,uint32_t>,uint32_t> copySizes; // EFB copy textures by size
};
void visit(const aurora::gfx::TextureRef* ref,unsigned holder,void* user) {
    auto& c=*static_cast<Census*>(user);
    const auto* t=static_cast<const Texture*>(ref);
    if(holder>=Census::Count)return;
    ++c.holders[holder].entries;
    for(const unsigned slot:{holder,Census::Count}) {
        if(!c.seen[slot].insert(t).second)continue;
        auto& h=c.holders[slot];
        ++h.textures;h.bytes+=pool_bytes(*t);
        if(!t->gpu && t->storageFailed)++h.noStorage; // its allocation failed: drawn as the missing texture
        if(slot==aurora::gx::texture::HolderCopy)++c.copySizes[{t->size.width,t->size.height}];
    }
}
}
// Receipts (a line holds 250 characters): the pool, who keeps its textures, and the system's memory.
// `tag` says when: at an area change, once the new area has settled, at a pool relief. Called where
// Aurora's caches are used: at the frame end once the GX worker has finished the frame, or on the
// worker itself during a relief.
void texture_memory(const char* tag) noexcept {
    char line[256];
    TwvGxmTexturePool pool{};
    if(twv_gxm_texture_pool && twv_gxm_texture_pool(&pool)) {
        std::snprintf(line,sizeof line,"%s used_kib=%u size_kib=%u largest_kib=%u fragments=%u live=%u retired=%u "
            "failures=%llu missing_binds=%llu resident_kib=%u resident_largest_kib=%u",tag,pool.used/1024,pool.size/1024,
            pool.largest/1024,pool.fragments,pool.live,pool.retired,(unsigned long long)pool.allocFailures,
            (unsigned long long)pool.missingBinds,pool.residentUsed/1024,pool.residentLargest/1024);
        twv::vita::telemetryText("texture_pool",line);
    }
    Census census;
    aurora::gx::texture::census(visit,&census);
    static const char* const names[Census::Count+1]={"object","content","palette","copy","bound","all"};
    int n=std::snprintf(line,sizeof line,"%s",tag);
    for(unsigned i=0;i<=Census::Count && n>0 && size_t(n)<sizeof line;++i) {
        const auto& h=census.holders[i];
        n+=std::snprintf(line+n,sizeof line-size_t(n)," %s=%u/%u/%llu/%u",names[i],h.entries,h.textures,
            (unsigned long long)(h.bytes/1024),h.noStorage);
    }
    twv::vita::telemetryText("texture_holders",line); // holder=entries/textures/KiB/without storage
    n=std::snprintf(line,sizeof line,"%s",tag);
    for(const auto& [size,count]:census.copySizes) {
        if(n<=0 || size_t(n)>=sizeof line)break;
        n+=std::snprintf(line+n,sizeof line-size_t(n)," %ux%u*%u",size.first,size.second,count);
    }
    twv::vita::telemetryText("texture_copies",line); // the EFB copy textures: width x height * how many
    const auto retry=aurora::gx::texture::storage_retry_stats();
    std::snprintf(line,sizeof line,"%s kept=%llu retried=%llu waiting=%llu",tag,(unsigned long long)retry.kept,
        (unsigned long long)retry.retried,(unsigned long long)retry.waiting);
    twv::vita::telemetryText("texture_retry",line); // textures without storage, made again later
    uint64_t heap=0,userFree=0,cdramFree=0;
    twv_vgl_memory_now(&heap,&userFree,&cdramFree);
    std::snprintf(line,sizeof line,"%s heap_kib=%llu user_free_kib=%llu cdram_free_kib=%llu",tag,
        (unsigned long long)(heap/1024),(unsigned long long)(userFree/1024),(unsigned long long)(cdramFree/1024));
    twv::vita::telemetryText("memory_system",line);
}
namespace {
// A few frames after an area change, when the pool is more than half full, the textures no frame
// drew in the last AreaReleaseDelay-2 frames are let go: the previous area's, and the content
// cache's that nothing else holds (kept only for a texture loaded again). The new area's textures
// then go into one free space instead of the holes between the previous ones, which is what had
// split the pool into 40 to 60 fragments within a few area changes (memory receipts, 26 Nov). Exact:
// a texture drawn again is made again, the same. The delay lets the GPU finish the frames that drew
// the previous area, so the memory is free at once. Receipt: texture_release (before -> after).
constexpr uint32_t AreaReleaseDelay=8,AreaReleasePercent=50;
uint32_t releaseFrames=0;
void release_after_area_change() noexcept {
    TwvGxmTexturePool before{},after{};
    if(!twv_gxm_texture_pool || !twv_gxm_texture_pool(&before) ||
       uint64_t(before.used)*100<=uint64_t(before.size)*AreaReleasePercent)return;
    // Idle for more than AreaReleaseDelay-2 frames: not drawn since about the frame the change was seen.
    aurora::gx::texture::release_unused(AreaReleaseDelay-2);
    count("texture_area_release");
    if(!twv_gxm_texture_pool(&after))return;
    char line[200];
    std::snprintf(line,sizeof line,"used_kib=%u->%u largest_kib=%u->%u fragments=%u->%u live=%u->%u retired=%u",
        before.used/1024,after.used/1024,before.largest/1024,after.largest/1024,before.fragments,after.fragments,
        before.live,after.live,after.retired);
    twv::vita::telemetryText("texture_release",line);
}
}
// Every frame end (backend.cpp end_frame), once the GX worker has finished the frame: Aurora's own
// texture sweep runs at the same point.
void texture_memory_frame() noexcept {
    const uint32_t frames=framesEnded.fetch_add(1,std::memory_order_relaxed)+1;
    if(frames%ReliefReceiptFrames==0)reliefReceiptDue.store(true,std::memory_order_relaxed);
    const uint32_t changes=areaChanges.load(std::memory_order_acquire);
    if(changes!=areaSeen) {
        areaSeen=changes;
        texture_memory("change");
        settleFrames=SettleFrames;
        releaseFrames=AreaReleaseDelay;
        return;
    }
    if(releaseFrames && !--releaseFrames)release_after_area_change();
    if(settleFrames && !--settleFrames)texture_memory("settled");
}
}
// runtime/area_probe.cpp (game thread): the stage, room, spawn point or layer the game started
// from changed.
extern "C" void twv_vgl_area_changed(void) {
    twv::vgl::areaChanges.fetch_add(1,std::memory_order_release);
}
extern "C" uint32_t twv_vgl_area_changes(void) {return twv::vgl::areaChanges.load(std::memory_order_acquire);}
// The same thread: that place is there, with nothing left to create.
extern "C" void twv_vgl_area_opened(void) {
    twv::vgl::areaOpen.store(twv_vgl_area_changes(),std::memory_order_release);
}
extern "C" uint32_t twv_vgl_area_open(void) {return twv::vgl::areaOpen.load(std::memory_order_acquire);}
// patches/aurora/0029: Aurora keeps a texture without storage only until its retry frame (every
// texture handle on this port is a twv::vgl::Texture).
bool aurora::gx::texture::storage_missing(const aurora::gfx::TextureRef& ref) noexcept {
    const auto& texture=static_cast<const twv::vgl::Texture&>(ref);
    return !texture.gpu && texture.storageFailed;
}
namespace aurora::gfx {
uint64_t calc_texture_size(wgpu::TextureFormat,uint32_t width,uint32_t height,uint32_t mips) noexcept {
    uint64_t total=0;
    size_t size=0;
    if(twv::vgl::rgba_chain_size(width,height,mips,size))total=size;
    return total;
}
wgpu::SamplerDescriptor TextureBind::get_descriptor() const noexcept {return {};}
TextureHandle new_static_texture_2d(uint32_t w,uint32_t h,uint32_t mips,u32 fmt,ArrayRef<uint8_t> data,bool tlut,const char*) noexcept {
    const bool deferred=!tlut&&twv_vita_bundle_feature(TWV_BUNDLE_TEXTURE_UPLOAD);
    auto texture=std::make_shared<twv::vgl::Texture>(w,h,mips,fmt,deferred);
    if(!tlut) twv::vgl::upload(*texture,data);
    else {
        // Palettes are linear, not GX tiled images. Use Aurora's actual TLUT
        // decoder; dynamic EFB index-to-palette conversion remains pending.
        if((fmt!=GX_TF_IA8&&fmt!=GX_TF_RGB565&&fmt!=GX_TF_RGB5A3)||
           !data.data()||data.size()<size_t(w)*2) {
            twv::vgl::count("tlut_upload_failure");return texture;
        }
        const auto converted=convert_tlut(fmt,w,data);
        if(converted.data.size()==size_t(w)*4) {
            // Kept on the CPU too: the map screens' pictures are coloured there (map_pass.cpp), which
            // does not need the TLUT's own storage, so it works even when the pool had no room for it.
            texture->cpu.assign(converted.data.data(),converted.data.data()+converted.data.size());
            if(texture->gpu) {
                twv_vgl_texture_write(texture->gpu,0,w,1,converted.data.data());
                twv::vgl::count("tluts_uploaded");
            } else twv::vgl::count("tlut_upload_failure");
        } else twv::vgl::count("tlut_upload_failure");
    }
    // Deferred ownership never escapes without initialized storage, including
    // unsupported formats and truncated sources. A texture the pool had no room for stays without
    // storage instead (an empty one would be drawn black for good): Aurora makes it again later
    // (patches/aurora/0029, storage_missing below).
    if(deferred&&!texture->gpu&&!texture->storageFailed) {
        texture->gpu=twv::vgl::allocate_storage(w,h,mips);
        if(!texture->gpu)texture->storageFailed=true;
    }
    texture->deferredUpload=false;
    return texture;
}
TextureHandle new_dynamic_texture_2d(uint32_t w,uint32_t h,uint32_t mips,u32 fmt,const char*) noexcept {
    return std::make_shared<twv::vgl::Texture>(w,h,mips,fmt);
}
// Aurora creates these only for GXCopyTex destinations and their conversions. Most are never
// written (a draw that samples such a copy is left out, backend.cpp), so they get no pool storage
// until something writes one: the map screens' palette conversion (map_pass.cpp) and the picture
// kept behind a menu (screen_copy.cpp). They used to take about 6 MiB of the 32 MiB pool for the
// whole session.
namespace {
TextureHandle new_copy_texture(uint32_t w,uint32_t h,u32 fmt) noexcept {
    auto texture=std::make_shared<twv::vgl::Texture>(w,h,1,fmt,true);
    texture->deferredUpload=false;texture->efbCopy=true;
    return texture;
}
}
TextureHandle new_render_texture(uint32_t w,uint32_t h,u32 fmt,const char*) noexcept {return new_copy_texture(w,h,fmt);}
TextureHandle new_conv_texture(uint32_t w,uint32_t h,u32 fmt,const char*) noexcept {return new_copy_texture(w,h,fmt);}
void write_texture(TextureRef& ref,ArrayRef<uint8_t> data) noexcept {twv::vgl::upload(static_cast<twv::vgl::Texture&>(ref),data);}
void queue_texture_upload(TextureUpload) {twv::vgl::count("unsupported_webgpu_texture_upload");}
void queue_texture_upload_data(const uint8_t*,uint32_t,uint32_t,wgpu::TexelCopyTextureInfo,wgpu::Extent3D) {twv::vgl::count("unsupported_webgpu_texture_upload");}
// Only the map screens' pictures are converted (map_pass.cpp): an 8-bit picture kept by its copy.
void queue_palette_conv(tex_palette_conv::ConvRequest request) {
    using twv::vgl::Texture;
    if(twv::vgl::map_palette_convert(static_cast<Texture*>(request.src.get()),static_cast<Texture*>(request.dst.get()),
                                     static_cast<Texture*>(request.tlut.get()),
                                     request.variant==tex_palette_conv::Variant::FromFloat8))return;
    twv::vgl::count("unsupported_efb_palette_conversion");
}
}
namespace aurora::gfx::texture_replacement {
StreamingStats process_streaming() noexcept {return {};}
std::optional<ReplacementResult> find_pointer_replacement(const GXTexObj_&) noexcept {return std::nullopt;}
std::optional<ReplacementResult> find_source_replacement(const GXTexObj_&,const texture::TextureSourceKey&) noexcept {return std::nullopt;}
bool should_build_source_key() noexcept {return false;}
std::string build_texture_replacement_name(const GXTexObj_&) noexcept {return {};}
std::string build_texture_replacement_name(const texture::TextureSourceKey&) noexcept {return {};}
}
