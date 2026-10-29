// V2 kernel capacity/performance diagnostic. It intentionally excludes ECS,
// text, lights and postprocess; it is never a full renderer acceptance result.
#include "Platform/Window.h"
#include "Renderer/Framebuffer.h"
#include "Renderer/ScreenCapture.h"
#include "Renderer/V2/RenderWorld.h"
#include "Renderer/V2/SnapshotRenderer.h"
#include "Core/Log.h"
#include "bench_thermal.h"
#include "nlohmann/json.hpp"
#include <SDL2/SDL.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace {
using Clock=std::chrono::steady_clock;
double ms(Clock::time_point start) {return std::chrono::duration<double,std::milli>(Clock::now()-start).count();}
double percentile(std::vector<double> values,double p) {
    if(values.empty()) return -1;
    std::sort(values.begin(),values.end());return values[std::size_t((values.size()-1)*p)];
}
void require(bool condition,const char* message) {if(!condition) throw std::runtime_error(message);}
}
int main(int argc,char** argv) {
    try {
        require(argc>=2,"usage: MyEngineFrontierBench <opengl|metal|vulkan> [--out path] [--shot path] [--mode static|moving|ysort] [--seconds 10] [--warmup 2] [--depth 1|2|3]");
        RenderBackend backend;require(RHI::parseBackend(argv[1],backend),"invalid backend");
        std::string output,shot,thermalLog,rawPath,mode="static";std::uint64_t frameLimit=0;double seconds=10,warmup=2;int depth=3,width=3840,height=2160,registered=1000000,visible=100000,changed=1000;
        for(int i=2;i<argc;++i) {
            const std::string option=argv[i];require(i+1<argc,"missing option value");const std::string value=argv[++i];
            if(option=="--thermal-log") thermalLog=value;else if(option=="--raw") rawPath=value;else if(option=="--frames") frameLimit=std::stoull(value);
            else if(option=="--out") output=value;else if(option=="--shot") shot=value;else if(option=="--mode") mode=value;
            else if(option=="--seconds") seconds=std::stod(value);else if(option=="--warmup") warmup=std::stod(value);
            else if(option=="--depth") depth=std::stoi(value);else if(option=="--width") width=std::stoi(value);else if(option=="--height") height=std::stoi(value);
            else if(option=="--registered") registered=std::stoi(value);else if(option=="--visible") visible=std::stoi(value);else if(option=="--changed") changed=std::stoi(value);
            else throw std::runtime_error("unknown option: "+option);
        }
        require(mode=="static" || mode=="moving" || mode=="ysort","invalid mode");
        require(depth>=1 && depth<=3 && width>0 && height>0 && width<=8192 && height<=8192 &&
                frameLimit<=100000000 && registered>=visible && registered<=2000000 && visible>=1000 && visible%1000==0 && changed>=0 && changed<=visible &&
                std::isfinite(seconds) && seconds>0 && seconds<=3600 && std::isfinite(warmup) && warmup>=0 && warmup<=120,"invalid benchmark bounds");
        std::atomic<bool> error{false};Log::setSink([&](Log::Level level,const std::string&){if(level==Log::Level::Error) error=true;});
        Window window;RenderDeviceOptions deviceOptions{static_cast<FrameDepth>(depth),true};
        require(window.init("Frontier V2 capacity",640,360,false,false,backend,false,deviceOptions),"device initialization failed");
        auto& device=*window.getDevice();device.enableFrameMeasurements(true);
        RenderV2::RendererContext context(device);RenderV2::SnapshotRenderer renderer(context);const auto view=renderer.createView();
        require(bool(view),"view creation failed");Framebuffer target;require(target.create(width,height),"4K target allocation failed");
        RenderV2::RenderWorld world;std::vector<RenderV2::ItemId> ids;std::vector<RenderV2::ItemData> moving;
        ids.reserve(changed);moving.reserve(changed);
        const auto createStart=Clock::now();
        for(int i=0;i<registered;++i) {
            RenderV2::ItemData item;item.transform.center={float(i%1000)*4,float(i/1000)*4,0};item.transform.axes={3,0,0,3};
            item.appearance.uvRect={0,0,1,1};item.appearance.color=packRGBA8({.2f+float(i%11)*.05f,.3f,.8f,.8f});
            item.order.ySort=mode=="ysort";item.order.y=item.transform.center.y;
            const auto created=world.create(item);require(created.second==RenderV2::WorldError::None,"world capacity exhausted");
            if(i<changed) {ids.push_back(created.first);moving.push_back(item);}
        }
        const auto extractionMs=ms(createStart);auto snapshot=world.freeze();
        RenderV2::RenderView options;const float top=float(visible/1000-1)*4+2;
        options.viewProjection=glm::ortho(-2.f,3998.f,-2.f,top);options.visibility.bounds={{-2,-2},{3998,top}};
        const auto capacity=snapshot.visible(options.visibility);require(capacity.items.size()==std::size_t(visible),"visibility fixture does not match requested count");
        std::uint64_t tick=0;RenderV2::DrawResult latest;double lastDrawMs=0;
        const auto frame=[&](bool animate) {
            const auto start=Clock::now();
            if(animate && mode!="static") {
                const float offset=.2f*std::sin(float(tick)*.03125f);
                RenderV2::SceneDelta delta;delta.changes.reserve(ids.size());
                for(std::size_t i=0;i<ids.size();++i) {
                    auto item=moving[i];item.transform.center.x+=offset;item.transform.center.y+=offset;
                    auto dirty=RenderV2::Dirty::Transform;
                    if(mode=="ysort") {item.order.y=item.transform.center.y;dirty=dirty|RenderV2::Dirty::Order;}
                    delta.changes.push_back({ids[i],dirty,std::move(item),false});
                }
                require(world.apply(delta)==RenderV2::WorldError::None,"moving delta failed");snapshot=world.freeze();
            }
            SDL_PumpEvents();require(window.beginFrame(false),"frame unavailable");target.bind();device.clear(.05f,.06f,.08f,1);
            const auto drawStart=Clock::now();latest=renderer.draw(view,snapshot,options);lastDrawMs=ms(drawStart);
            require(bool(latest) && latest.visible==std::size_t(visible),"snapshot draw failed or lost visible items");
            target.unbind();window.endFrame();++tick;require(!device.hasDeviceError() && !error,"GPU/validation error");return ms(start);
        };
        // Fixed-state image outside timing; moving/ysort captures are identical
        // across devices even though measured runs execute different frame counts.
        frame(false);require(device.waitIdle(),"preview drain failed");
        if(!shot.empty()) {
            std::vector<unsigned char> pixels;int w=0,h=0;
            require(device.readRenderTarget(target.getHandle(),pixels,w,h),"capture failed");
            require(ScreenCapture::writePNG(shot,pixels,w,h),"PNG write failed");
        }
        BenchThermalTrace thermal;thermal.enabled=!thermalLog.empty();
        if(thermal.enabled) thermal.points.reserve(std::max<std::size_t>(std::size_t(seconds+warmup)+16,frameLimit?4096:0));
        const auto thermalOrigin=Clock::now();
        auto writeThermal=[&](bool completed) {
            if(!thermal.enabled) return;
            nlohmann::json points=nlohmann::json::array();
            for(const auto& point:thermal.points) points.push_back({{"elapsed_ms",point.elapsedMs},{"submitted_frame",point.frame},{"state",point.state},{"phase",point.phase==0?"warmup":"measurement"}});
            std::ofstream file(thermalLog);require(bool(file),"thermal log open failed");
            file<<nlohmann::json{{"schema",1},{"source","NSProcessInfo.thermalState"},{"interval_target_ms",1000},
                {"completed",completed},{"samples",std::move(points)}}.dump(2)<<'\n';require(bool(file),"thermal log write failed");
        };
        bool critical=thermal.sample(ms(thermalOrigin),device.frameNumber(),0,true);
        const auto warmStart=Clock::now();
        while(!critical && ms(warmStart)<warmup*1000) {
            frame(true);if(thermal.enabled) critical=thermal.sample(ms(thermalOrigin),device.frameNumber(),0);
        }
        require(device.waitIdle(),"warmup drain failed");
        if(critical) {writeThermal(false);throw std::runtime_error("critical thermal state during warmup; raw thermal history preserved");}
        // Fixed-work dynamic comparisons replay the same timed trajectory even
        // when devices execute different numbers of warmup frames.
        if(frameLimit) {tick=0;frame(true);require(device.waitIdle(),"trajectory reset drain failed");}
        GraphicsDevice::GpuSample sample;while(device.pollGpuSample(sample)) {}
        const auto thermalMeasurementStart=thermal.enabled?ms(thermalOrigin):0;
        critical=thermal.sample(thermalMeasurementStart,device.frameNumber(),1,true);
        if(critical) {writeThermal(false);throw std::runtime_error("critical thermal state before measurement; raw thermal history preserved");}
        const auto firstFrame=device.frameNumber(),firstTick=tick;
        std::vector<double> times,gpu,drawTimes,slotWait,submit,ends;
        const auto reserve=static_cast<size_t>(std::min<double>(frameLimit?double(frameLimit):seconds*5000,1000000));
        for(auto* values:{&times,&drawTimes,&slotWait,&submit}) values->reserve(reserve);
        if(!rawPath.empty()) ends.reserve(reserve);
        std::uint64_t uploads=0,draws=0,barriers=0,transitions=0,passes=0,submits=0,pipelines=0,staging=0,retired=0;const auto begin=Clock::now();
        while(!critical && (frameLimit?times.size()<frameLimit:ms(begin)<seconds*1000)) {
            times.push_back(frame(true));const auto counters=device.frameCounters();uploads+=counters.uploadBytes;draws+=latest.draws;
            barriers+=counters.imageBarriers;transitions+=counters.layoutTransitions;passes+=counters.renderPasses;
            submits+=counters.queueSubmits;pipelines+=counters.pipelineCreations;
            staging=std::max(staging,counters.stagingBytes);retired=std::max(retired,counters.retiredBytes);
            drawTimes.push_back(lastDrawMs);slotWait.push_back(counters.slotWaitMs);submit.push_back(counters.submitMs);
            while(device.pollGpuSample(sample)) if(sample.frame>firstFrame) gpu.push_back(sample.milliseconds);
            if(thermal.enabled) critical=thermal.sample(ms(thermalOrigin),device.frameNumber(),1);
            if(!rawPath.empty()) ends.push_back(ms(begin));
        }
        const auto loopElapsed=ms(begin);
        require(device.waitIdle(),"measurement drain failed");const auto elapsed=ms(begin);
        while(device.pollGpuSample(sample)) if(sample.frame>firstFrame) gpu.push_back(sample.milliseconds);
        critical=thermal.sample(ms(thermalOrigin),device.frameNumber(),1,true)||critical;
        writeThermal(!critical);
        require(!times.empty(),"no measured frames");
        if(!rawPath.empty()) {
            // Raw evidence is buffered during timing, then written after the
            // GPU drain. Whole-run FPS includes the final drain separately.
            std::ofstream file(rawPath);require(bool(file),"raw frame file open failed");
            file<<"frame,end_ms,frame_ms,draw_cpu_ms,slot_wait_ms,submit_ms\n"<<std::setprecision(17);
            for(size_t i=0;i<times.size();++i)
                file<<i+1<<','<<ends[i]<<','<<times[i]<<','<<drawTimes[i]<<','<<slotWait[i]<<','<<submit[i]<<'\n';
            require(bool(file),"raw frame file write failed");
        }
        nlohmann::json result={{"scope","render_world_kernel"},{"accepted",false},{"backend",argv[1]},{"device",device.deviceName()},
            {"mode",mode},{"width",width},{"height",height},{"registered",registered},{"visible",visible},{"changed",mode=="static"?0:changed},
            {"completed",!critical},{"stop_reason",critical?"critical_thermal":"completed"},{"timing_mode",frameLimit?"fixed_frames":"fixed_seconds"},{"frame_limit",frameLimit},
            {"thermal_logging",thermal.enabled},{"thermal_sample_count",thermal.points.size()},
            {"thermal_measurement_start_ms",thermalMeasurementStart},{"trajectory_first_tick",firstTick},
            {"raw_frame_logging",!rawPath.empty()},{"frame_loop_ms",loopElapsed},{"drain_ms",elapsed-loopElapsed},
            {"requested_depth",depth},{"effective_depth",device.framesInFlight()},{"seconds_requested",seconds},{"warmup_seconds",warmup},
            {"frames",times.size()},{"elapsed_ms",elapsed},{"fps",times.size()*1000/elapsed},{"frame_p50_ms",percentile(times,.5)},
            {"frame_p95_ms",percentile(times,.95)},{"frame_p99_ms",percentile(times,.99)},{"gpu_p50_ms",percentile(gpu,.5)},{"gpu_samples",gpu.size()},
            {"draw_cpu_p50_ms",percentile(drawTimes,.5)},{"slot_wait_p50_ms",percentile(slotWait,.5)},{"submit_p50_ms",percentile(submit,.5)},
            {"upload_bytes_per_frame",double(uploads)/times.size()},{"draws_per_frame",double(draws)/times.size()},
            {"initial_extraction_ms",extractionMs},{"candidate_items_tested",capacity.itemsTested},{"spatial_pages_visited",capacity.pagesVisited},
            {"image_barriers_per_frame",double(barriers)/times.size()},{"layout_transitions_per_frame",double(transitions)/times.size()},
            {"render_passes_per_frame",double(passes)/times.size()},{"queue_submits_per_frame",double(submits)/times.size()},
            {"pipeline_creations",pipelines},{"max_staging_bytes",staging},{"max_retired_bytes",retired},
            {"retained_packet_cap",device.maxRetainedSpritesPerDraw()},{"buffer_storage_bytes",device.bufferStorageBytes()}};
        if(!output.empty()) {std::ofstream file(output);require(bool(file),"result file open failed");file<<result.dump(2)<<'\n';require(bool(file),"result file write failed");}
        std::cout<<"FRONTIER_RESULT "<<result.dump()<<'\n';return critical?3:0;
    } catch(const std::exception& error) {std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
}
