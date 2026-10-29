#pragma once
// Internal compiler/cache implementation. No Metal types enter the public ABI.
#include <filesystem>
#include <sstream>
#include <unordered_map>

namespace MetalNative {
class PipelineCompiler {
    id<MTLDevice> m_device=nil;
    id<MTLBinaryArchive> m_archive=nil;
    NSURL* m_path=nil;
    bool m_dirty=false;
    struct Function { id<MTLFunction> native=nil;id<MTLLibrary> library=nil;NSString* name=nil;MTLFunctionConstantValues* constants=nil; };
    std::unordered_map<void*,Function> m_functions;
#if MYENGINE_HAS_METAL4_SDK
    id<MTL4Compiler> m_compiler=nil;
    id<MTL4PipelineDataSetSerializer> m_serializer=nil;
    id<MTL4Archive> m_modernArchive=nil;
    MTL4CompilerTaskOptions* m_options=nil;
    MTL4FunctionDescriptor* descriptor(id<MTLFunction> function) API_AVAILABLE(macos(26.0)) {
        const auto it=m_functions.find((__bridge void*)function);
        if(it==m_functions.end()) return nil; // runtime custom shaders use the legacy compiler
        const auto& source=it->second;
        auto base=[MTL4LibraryFunctionDescriptor new];base.library=source.library;base.name=source.name;
        if(!source.constants) return base;
        auto specialized=[MTL4SpecializedFunctionDescriptor new];specialized.functionDescriptor=base;specialized.constantValues=source.constants;return specialized;
    }
#endif
public:
    std::uint64_t creations=0,archiveHits=0,archiveMisses=0;
    bool init(id<MTLDevice> device,bool modern,std::uint64_t sourceHash) {
        m_device=device;
        // Shader Validation instruments live shader IR and is incompatible
        // with binary archives, including archives loaded by the MTL4 compiler.
        const auto validation=std::getenv("MTL_SHADER_VALIDATION");
        const bool shaderValidation=validation && std::strtol(validation,nullptr,10)!=0;
        if(!shaderValidation) {
            namespace fs=std::filesystem;
            fs::path directory;
            if(const auto override=std::getenv("MYENGINE_PIPELINE_CACHE_DIR")) directory=fs::u8path(override);
            else if(char* pref=SDL_GetPrefPath("MyEngine","MyEngine")) {directory=fs::u8path(pref)/"pipeline-cache";SDL_free(pref);}
            // Older caches may contain binaries collected under validation.
            std::ostringstream key;key<<"metal-v2-"<<device.registryID<<'-'<<std::hex<<sourceHash<<'-';
            for(unsigned char c:std::string(NSProcessInfo.processInfo.operatingSystemVersionString.UTF8String)) sourceHash=(sourceHash^c)*1099511628211ull;
            key<<sourceHash<<(modern?"-metal4.archive":"-legacy.archive");
            std::error_code error;
            if(!directory.empty()) {fs::create_directories(directory,error);if(!error) m_path=[NSURL fileURLWithPath:@((directory/key.str()).c_str())];}
        }
        NSError* nativeError=nil;
#if MYENGINE_HAS_METAL4_SDK
        if(modern) {
            if(@available(macOS 26.0,*)) {
                if(!shaderValidation) {
                    auto capture=[MTL4PipelineDataSetSerializerDescriptor new];capture.configuration=MTL4PipelineDataSetSerializerConfigurationCaptureBinaries;
                    m_serializer=[device newPipelineDataSetSerializerWithDescriptor:capture];
                }
                auto desc=[MTL4CompilerDescriptor new];desc.pipelineDataSetSerializer=m_serializer;
                m_compiler=[device newCompilerWithDescriptor:desc error:&nativeError];
                if(!m_compiler) {LOG_ERROR("Metal4 compiler: "<<nativeError.localizedDescription.UTF8String);return false;}
                if(m_path && [[NSFileManager defaultManager] fileExistsAtPath:m_path.path])
                    m_modernArchive=[device newArchiveWithURL:m_path error:&nativeError];
                m_options=[MTL4CompilerTaskOptions new];
                if(m_modernArchive) m_options.lookupArchives=@[m_modernArchive];
                LOG_INFO("Metal pipeline compiler: metal4, archive="<<(shaderValidation?"disabled(shader-validation)":m_modernArchive?"loaded":"cold"));
                return true;
            }
            return false;
        }
#else
        if(modern) return false;
#endif
        if(shaderValidation) {
            LOG_INFO("Metal pipeline compiler: legacy, archive=disabled(shader-validation)");
            return true;
        }
        auto desc=[MTLBinaryArchiveDescriptor new];
        if(m_path && [[NSFileManager defaultManager] fileExistsAtPath:m_path.path]) desc.url=m_path;
        m_archive=[device newBinaryArchiveWithDescriptor:desc error:&nativeError];
        if(!m_archive) {desc.url=nil;m_archive=[device newBinaryArchiveWithDescriptor:desc error:nil];}
        LOG_INFO("Metal pipeline compiler: legacy, archive="<<(desc.url && m_archive?"loaded":"cold"));
        return true; // a cache is optional, including read-only/unavailable storage
    }
    id<MTLFunction> function(id<MTLLibrary> library,NSString* name,MTLFunctionConstantValues* values=nil,NSError** error=nullptr) {
        id<MTLFunction> result=values?[library newFunctionWithName:name constantValues:values error:error]:[library newFunctionWithName:name];
        if(result) m_functions[(__bridge void*)result]={result,library,name,[values copy]};
        return result;
    }
    id<MTLRenderPipelineState> render(MTLRenderPipelineDescriptor* source,NSError** error) {
        ++creations;
#if MYENGINE_HAS_METAL4_SDK
        if(@available(macOS 26.0,*)) if(m_compiler) {
            auto vertex=descriptor(source.vertexFunction),fragment=descriptor(source.fragmentFunction);
            if(vertex && fragment) {
                auto desc=[MTL4RenderPipelineDescriptor new];desc.vertexFunctionDescriptor=vertex;desc.fragmentFunctionDescriptor=fragment;
                desc.vertexDescriptor=source.vertexDescriptor;desc.rasterSampleCount=source.rasterSampleCount;
                for(NSUInteger i=0;i<8;++i) {
                    auto a=source.colorAttachments[i];auto b=desc.colorAttachments[i];b.pixelFormat=a.pixelFormat;
                    b.blendingState=a.blendingEnabled?MTL4BlendStateEnabled:MTL4BlendStateDisabled;
                    b.sourceRGBBlendFactor=a.sourceRGBBlendFactor;b.destinationRGBBlendFactor=a.destinationRGBBlendFactor;b.rgbBlendOperation=a.rgbBlendOperation;
                    b.sourceAlphaBlendFactor=a.sourceAlphaBlendFactor;b.destinationAlphaBlendFactor=a.destinationAlphaBlendFactor;b.alphaBlendOperation=a.alphaBlendOperation;b.writeMask=a.writeMask;
                }
                auto result=[m_compiler newRenderPipelineStateWithDescriptor:desc compilerTaskOptions:m_options error:error];
                m_dirty|=result!=nil;return result;
            }
        }
#endif
        if(m_archive) {
            source.binaryArchives=@[m_archive];NSError* miss=nil;
            auto result=[m_device newRenderPipelineStateWithDescriptor:source options:MTLPipelineOptionFailOnBinaryArchiveMiss reflection:nil error:&miss];
            if(result) {++archiveHits;return result;}
            ++archiveMisses;
            if([m_archive addRenderPipelineFunctionsWithDescriptor:source error:&miss]) m_dirty=true;
        }
        auto result=[m_device newRenderPipelineStateWithDescriptor:source error:error];
        if(!result && m_archive) {source.binaryArchives=nil;result=[m_device newRenderPipelineStateWithDescriptor:source error:error];}
        return result;
    }
    id<MTLComputePipelineState> compute(id<MTLFunction> function,NSError** error) {
        ++creations;
#if MYENGINE_HAS_METAL4_SDK
        if(@available(macOS 26.0,*)) if(m_compiler) {
            auto entry=descriptor(function);
            if(entry) {
                auto desc=[MTL4ComputePipelineDescriptor new];desc.computeFunctionDescriptor=entry;
                auto result=[m_compiler newComputePipelineStateWithDescriptor:desc compilerTaskOptions:m_options error:error];
                m_dirty|=result!=nil;return result;
            }
        }
#endif
        auto desc=[MTLComputePipelineDescriptor new];desc.computeFunction=function;
        if(m_archive) {
            desc.binaryArchives=@[m_archive];NSError* miss=nil;
            auto result=[m_device newComputePipelineStateWithDescriptor:desc options:MTLPipelineOptionFailOnBinaryArchiveMiss reflection:nil error:&miss];
            if(result) {++archiveHits;return result;}
            ++archiveMisses;if([m_archive addComputePipelineFunctionsWithDescriptor:desc error:&miss]) m_dirty=true;
        }
        auto result=[m_device newComputePipelineStateWithDescriptor:desc options:MTLPipelineOptionNone reflection:nil error:error];
        if(!result && m_archive) {desc.binaryArchives=nil;result=[m_device newComputePipelineStateWithDescriptor:desc options:MTLPipelineOptionNone reflection:nil error:error];}
        return result;
    }
    void shutdown() {
        if(!m_device) return;
        if(m_path && m_dirty) {
            auto temporary=[NSURL fileURLWithPath:[m_path.path stringByAppendingFormat:@".%@.tmp",NSUUID.UUID.UUIDString]];
            NSError* error=nil;bool saved=false;
#if MYENGINE_HAS_METAL4_SDK
            if(@available(macOS 26.0,*)) if(m_serializer) saved=[m_serializer serializeAsArchiveAndFlushToURL:temporary error:&error];
#endif
            if(!saved && m_archive) saved=[m_archive serializeToURL:temporary error:&error];
            if(saved) {std::error_code code;std::filesystem::rename(temporary.path.UTF8String,m_path.path.UTF8String,code);
                if(code) [[NSFileManager defaultManager] removeItemAtURL:temporary error:nil];}
            else LOG_WARN("Metal pipeline archive save skipped: "<<(error?error.localizedDescription.UTF8String:"unavailable"));
        }
        LOG_INFO("Metal pipeline cache: creations="<<creations<<", legacy_hits="<<archiveHits<<", legacy_misses="<<archiveMisses);
        m_functions.clear();m_archive=nil;m_device=nil;m_path=nil;m_dirty=false;
#if MYENGINE_HAS_METAL4_SDK
        m_compiler=nil;m_serializer=nil;m_modernArchive=nil;m_options=nil;
#endif
    }
};
}
