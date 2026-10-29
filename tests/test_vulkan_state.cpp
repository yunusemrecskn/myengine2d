#include "RHI/VulkanImageState.h"
#include "RHI/QueueTimeline.h"
#include <cstdio>
#include <stdexcept>

namespace {
unsigned checks=0;
void require(bool condition,const char* message) {++checks;if(!condition) throw std::runtime_error(message);}
}
int main() {
    try {
        using namespace RHI;
        VulkanImageState image;
        auto use=[&](VkImageLayout layout,VkPipelineStageFlags stage,VkAccessFlags access){return useVulkanImage(image,layout,stage,access);};
        auto barrier=use(VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        require(barrier.needed && barrier.oldLayout==VK_IMAGE_LAYOUT_UNDEFINED,"first attachment transition");
        barrier=use(VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        require(barrier.needed && barrier.sourceAccess==VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,"same-layout WAW between render scopes");
        barrier=use(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_SHADER_READ_BIT);
        require(barrier.needed && barrier.sourceStage==VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,"attachment->fragment RAW");
        require(!use(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_SHADER_READ_BIT).needed,"repeated fragment read has no dependency");
        barrier=use(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,VK_ACCESS_SHADER_READ_BIT);
        require(barrier.needed && barrier.sourceAccess==VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,"vertex reader retains actual writer");
        barrier=use(VK_IMAGE_LAYOUT_GENERAL,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_SHADER_WRITE_BIT);
        require((barrier.sourceStage&VK_PIPELINE_STAGE_VERTEX_SHADER_BIT) && (barrier.sourceStage&VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT),"overwrite waits for both readers");
        barrier=use(VK_IMAGE_LAYOUT_GENERAL,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_SHADER_WRITE_BIT);
        require(barrier.needed && barrier.sourceAccess==VK_ACCESS_SHADER_WRITE_BIT,"same-layout compute WAW");
        barrier=use(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_READ_BIT);
        require(barrier.needed && barrier.sourceAccess==VK_ACCESS_SHADER_WRITE_BIT,"compute->readback RAW");
        barrier=use(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT);
        require((barrier.sourceStage&VK_PIPELINE_STAGE_TRANSFER_BIT)!=0,"transfer WAR execution scope");
        VulkanImageState noWriter;
        useVulkanImage(noWriter,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_SHADER_READ_BIT);
        require(!useVulkanImage(noWriter,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,VK_ACCESS_SHADER_READ_BIT).needed,"read/read without writer needs no memory dependency");
        VulkanImageState mips[3];
        useVulkanImage(mips[1],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT);
        require(mips[0].layout==VK_IMAGE_LAYOUT_UNDEFINED && mips[2].layout==VK_IMAGE_LAYOUT_UNDEFINED,"mip state independence");

        QueueTimeline queue;queue.reset(42,7);
        const auto upload=queue.submitted();
        queue.complete(upload);
        require(queue.ready(upload),"successful upload completion");
        require(!queue.ready(upload,1,0),"completed upload cannot release unsubmitted frame pin");
        const auto frame=queue.submitted();
        require(frame.serial>upload.serial && !queue.ready(frame),"actual frame submit is ordered after upload");
        queue.complete(frame);
        require(queue.ready(frame,1,1),"frame and submission both complete");
        auto wrongQueue=frame;wrongQueue.queue=8;
        require(!queue.ready(wrongQueue),"queue ownership");
        queue.reset(43,7);queue.complete(frame);
        require(!queue.ready(frame),"old-device completion cannot retire new-device resources");
        const auto next=queue.submitted();require(!queue.ready(next),"wrong epoch did not advance completion");
        auto future=next;future.serial+=100;queue.complete(future);
        require(!queue.ready(next),"unknown submission cannot advance completion");
        queue.complete(next);require(queue.ready(next),"new epoch completion");
        std::printf("PASS Vulkan hazards / mip states / submission tokens: %u checks\n",checks);return 0;
    } catch(const std::exception& error) {std::fprintf(stderr,"FAIL %s\n",error.what());return 1;}
}
