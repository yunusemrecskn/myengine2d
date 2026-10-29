#pragma once
#include "RHI/GraphicsDevice.h"
#include <cstddef>
#include <cstring>
#include <limits>
#include <unordered_map>

// No GPU or window: deterministic allocation failures and lifetime transitions.
class FakeGraphicsDevice final : public GraphicsDevice {
public:
    FakeGraphicsDevice() { markResourceOwnerReady(); }
    bool failCreate = false, frameAvailable = true, failDuringBegin = false;
    unsigned destroyed = 0, binds = 0, begins = 0;
    unsigned destroyedTextures=0,destroyedBuffers=0,destroyedShaders=0;
    bool wrongThreadDelete=false;
    bool malformedReadback=false;
    bool asyncReadbacks=true,failAsyncReadback=false,throwAsyncReadback=false,frameActive=false;
    unsigned readbacks=0,asyncSubmissions=0,idleCalls=0;
    struct AsyncJob {RHI::ReadbackData data;bool ready=false;};
    RHI::ReadbackQueue<AsyncJob> asyncQueue;
    std::unordered_map<RenderTargetHandle,RenderTargetFormat> targetFormats;
    const std::thread::id ownerThread=std::this_thread::get_id();
    RenderTargetHandle bound = 0, next = 1;
    std::uint64_t bufferLimit=std::numeric_limits<std::ptrdiff_t>::max();
    std::uint64_t maxBufferBytes() const override { return bufferLimit; }
    std::uint32_t maxTextureDimension() const override { return 16384; }
    std::unordered_map<RenderTargetHandle, std::pair<int,int>> targets;
    struct Texture {int width=0,height=0;std::vector<unsigned char> pixels;};
    struct Sprites {std::vector<SpriteTransform> transforms;std::vector<SpriteAppearance> appearances;};
    std::unordered_map<TextureHandle,Texture> textures;
    std::unordered_map<RenderTargetHandle,TextureHandle> colors;
    std::unordered_map<InstanceBufferHandle,std::vector<QuadInstance>> instances;
    std::unordered_map<InstanceBufferHandle,Sprites> sprites;
    std::unordered_map<ShaderHandle,std::string> shaders;
    RenderBackend backend() const override { return RenderBackend::OpenGL; }
    const char* deviceName() const override { return "fake"; }
    bool init(SDL_Window*, bool) override { markResourceOwnerReady();return true; }
    void shutdown() override {
        invalidateResourceOwners();asyncQueue.clearAfterIdle([](auto&){});targetFormats.clear();
        targets.clear();textures.clear();colors.clear();instances.clear();sprites.clear();shaders.clear();bound=0;next=1;frameActive=false;
    }
    void onResize(int,int) override {}
    bool beginFrame(bool) override { ++begins; if(failDuringBegin) deviceError(); frameActive=frameAvailable && !hasDeviceError();return frameActive; }
    void endFrame() override {frameActive=false;}
    bool isFrameActive() const override {return frameActive;}
    bool waitIdle() override {++idleCalls;completeReadbacks();collectReadbacks();return true;}
    void loseDevice() { deviceError(); }
    void bindRenderTarget(RenderTargetHandle value) override { bound=value; ++binds; }
    void clear(float,float,float,float) override {}
    void setViewport(int,int,int,int) override {}
    void setScissor(int,int,int,int) override {}
    void clearScissor() override {}
    TextureHandle createTexture(const TextureDesc& desc) override {
        if(failCreate || desc.width<=0 || desc.height<=0) return 0;
        Texture texture;texture.width=desc.width;texture.height=desc.height;texture.pixels.resize(std::size_t(desc.width)*desc.height*4);
        if(desc.pixels && desc.channels==4) std::memcpy(texture.pixels.data(),desc.pixels,texture.pixels.size());
        const auto handle=next++;textures.emplace(handle,std::move(texture));return handle;
    }
    void destroyTexture(TextureHandle texture) override {
        if(textures.erase(texture)) {++destroyedTextures;wrongThreadDelete|=std::this_thread::get_id()!=ownerThread;}
    }
    void updateTexture(TextureHandle texture,const void* pixels) override {
        if(auto it=textures.find(texture);it!=textures.end() && pixels) std::memcpy(it->second.pixels.data(),pixels,it->second.pixels.size());
    }
    bool getTextureSize(TextureHandle texture,int& w,int& h) const override {
        const auto it=textures.find(texture);if(it==textures.end()) return false;w=it->second.width;h=it->second.height;return true;
    }
    bool replaceTexture(TextureHandle texture,const TextureDesc& desc) override {
        if(!textures.count(texture)) return false;const auto fresh=createTexture(desc);if(!fresh) return false;
        textures[texture]=std::move(textures.at(fresh));textures.erase(fresh);return true;
    }
    RenderTargetHandle createRenderTarget(int w,int h,RenderTargetFormat format) override {
        if(failCreate || w<=0 || h<=0) return 0;
        const auto handle=next++;targets.emplace(handle,std::make_pair(w,h));targetFormats.emplace(handle,format);
        TextureDesc desc;desc.width=w;desc.height=h;colors[handle]=createTexture(desc);return handle;
    }
    RenderTargetHandle currentRenderTarget() const override { return bound; }
    bool targetSize(RenderTargetHandle target,int& w,int& h) const override {
        const auto it=targets.find(target); if(it==targets.end()) return false;
        w=it->second.first;h=it->second.second;return true;
    }
    void destroyRenderTarget(RenderTargetHandle target) override {
        if(targets.erase(target)) {
            targetFormats.erase(target);
            ++destroyed;wrongThreadDelete|=std::this_thread::get_id()!=ownerThread;
            destroyTexture(colors.at(target));colors.erase(target);
        }
        if(bound==target) bound=0;
    }
    TextureHandle renderTargetTexture(RenderTargetHandle target) const override {
        const auto it=colors.find(target);return it==colors.end()?0:it->second;
    }
    bool readRenderTarget(RenderTargetHandle target,std::vector<unsigned char>& pixels,int& w,int& h) override {
        ++readbacks;if(!targetSize(target,w,h)) return false;pixels=textures.at(colors.at(target)).pixels;
        if(malformedReadback && !pixels.empty()) pixels.pop_back();return true;
    }
    RHI::ReadbackCapabilities asyncReadbackCapabilities() const override {
        return {asyncReadbacks && asyncQueue.enabled(),false,false,false,asyncQueue.limits()};
    }
    RHI::ReadbackRequestResult enqueueReadback(RenderTargetHandle target,std::uint64_t maxBytes) override {
        using Error=RHI::ReadbackError;
        if(!asyncReadbacks) return {0,Error::Unsupported};
        if(frameActive) return {0,Error::InvalidState};
        int w=0,h=0;if(!targetSize(target,w,h)) return {0,Error::InvalidTarget};
        if(targetFormats.at(target)!=RenderTargetFormat::RGBA8) return {0,Error::Unsupported};
        const auto reserved=asyncQueue.reserve(RHI::readbackLayout(w,h,1,bufferLimit),maxBytes);if(!reserved) return reserved;
        RHI::ReadbackReservation rollback(asyncQueue,reserved.handle,[](auto&){});
        auto& data=asyncQueue.get(reserved.handle)->native.data;
        data.rgba=textures.at(colors.at(target)).pixels;data.width=w;data.height=h;data.rowStride=std::size_t(w)*4;
        if(throwAsyncReadback) throw std::bad_alloc();
        if(failAsyncReadback) return {0,Error::BackendFailure};
        asyncQueue.submitted(reserved.handle);++asyncSubmissions;return reserved;
    }
    RHI::ReadbackPollResult pollReadback(RHI::ReadbackHandle handle,RHI::ReadbackData& output) override {
        const auto* entry=asyncQueue.get(handle);if(!entry || entry->abandoned) return {};
        if(!entry->native.ready) return {RHI::ReadbackState::Pending,RHI::ReadbackError::None};
        auto result=entry->native.data;if(malformedReadback && !result.rgba.empty()) result.rgba.pop_back();
        asyncQueue.erase(handle,[](auto&){},true);output=std::move(result);return {RHI::ReadbackState::Ready,RHI::ReadbackError::None};
    }
    bool cancelReadback(RHI::ReadbackHandle handle) override {
        if(!asyncQueue.abandon(handle)) return false;collectReadbacks();return true;
    }
    void completeReadbacks() {for(auto& pair:asyncQueue.entries()) pair.second.native.ready=true;}
    void collectReadbacks() override {
        auto& entries=asyncQueue.entries();
        for(auto it=entries.begin();it!=entries.end();) {
            const auto handle=it->first;const auto& entry=(it++)->second;
            if(entry.abandoned && entry.native.ready) asyncQueue.erase(handle,[](auto&){});
        }
    }
    RHI::ReadbackStats readbackStats() const override {return asyncQueue.stats();}
    void requestBackbufferCapture() override {}
    bool fetchCapture(std::vector<unsigned char>&,int&,int&) override { return false; }
    void submitBatch(const BatchDrawDesc&) override {}
    void submitMesh(const MeshDrawDesc&) override {}
    InstanceBufferHandle createInstanceBuffer(const QuadInstance* data,size_t count) override {
        if(failCreate) return 0;const auto handle=next++;auto& result=instances[handle];if(count) result.assign(data,data+count);return handle;
    }
    void updateInstanceBuffer(InstanceBufferHandle buffer,const QuadInstance* data,size_t count) override {
        if(auto it=instances.find(buffer);it!=instances.end()) {if(count) it->second.assign(data,data+count);else it->second.clear();}
    }
    void destroyInstanceBuffer(InstanceBufferHandle buffer) override {
        if(instances.erase(buffer)) {++destroyedBuffers;wrongThreadDelete|=std::this_thread::get_id()!=ownerThread;}
    }
    bool supportsSpriteStreams() const override {return true;}
    InstanceBufferHandle createSpriteBuffer(const SpriteStreamUpdate& update) override {
        if(failCreate) return 0;const auto handle=next++;sprites[handle];updateSpriteBuffer(handle,update);return handle;
    }
    void updateSpriteBuffer(InstanceBufferHandle buffer,const SpriteStreamUpdate& update) override {
        if(auto it=sprites.find(buffer);it!=sprites.end()) {
            if(update.count) {it->second.transforms.assign(update.transforms,update.transforms+update.count);it->second.appearances.assign(update.appearances,update.appearances+update.count);}
            else it->second={};
        }
    }
    void destroySpriteBuffer(InstanceBufferHandle buffer) override {
        if(sprites.erase(buffer)) {++destroyedBuffers;wrongThreadDelete|=std::this_thread::get_id()!=ownerThread;}
    }
    void submitRetained(const RetainedDrawDesc&) override {}
    ShaderHandle createShader(const ShaderDesc& desc,std::string& error) override {
        if(failCreate) {error="injected shader failure";return 0;}
        const auto handle=next++;shaders[handle]=desc.glsl?desc.glsl:"";error.clear();return handle;
    }
    void destroyShader(ShaderHandle shader) override {
        if(shaders.erase(shader)) {++destroyedShaders;wrongThreadDelete|=std::this_thread::get_id()!=ownerThread;}
    }
    void drawFullscreen(const FullscreenDesc&) override {}
    NativeDeviceInfo nativeInfo() const override { return {}; }
    bool beginNativePass(NativePass&) override { return false; }
    void nativeStateChanged() override {}
    bool nativeTexture(TextureHandle,NativeTexture&) const override { return false; }
};
