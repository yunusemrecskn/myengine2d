#pragma once
#include <vulkan/vulkan.h>

namespace RHI {
// One color mip, one queue. Keep the last writer until every new reader stage
// has visibility; read->read alone must not hide a writer from a vertex reader.
struct VulkanImageState {
    VkImageLayout layout=VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags writerStage=VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkAccessFlags writerAccess=0;
    VkPipelineStageFlags readerStages=0,visibleStages=0;
};
struct VulkanImageDependency {
    bool needed=false;
    VkImageLayout oldLayout=VK_IMAGE_LAYOUT_UNDEFINED,newLayout=VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags sourceStage=0,destinationStage=0;
    VkAccessFlags sourceAccess=0,destinationAccess=0;
};
inline VulkanImageDependency useVulkanImage(VulkanImageState& state,VkImageLayout layout,
                                           VkPipelineStageFlags stages,VkAccessFlags access) {
    constexpr VkAccessFlags writes=VK_ACCESS_TRANSFER_WRITE_BIT|VK_ACCESS_SHADER_WRITE_BIT|
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_HOST_WRITE_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
    const bool write=(access&writes)!=0;
    const bool layoutChange=layout!=state.layout;
    const bool unseenWriter=state.writerAccess && (stages&~state.visibleStages);
    VulkanImageDependency result;
    result.needed=layoutChange || (write && (state.writerAccess || state.readerStages)) || unseenWriter;
    result.oldLayout=state.layout;result.newLayout=layout;
    result.sourceStage=state.writerStage|(write || layoutChange?state.readerStages:0);
    if(!result.sourceStage) result.sourceStage=VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    result.sourceAccess=state.writerAccess;
    result.destinationStage=stages;result.destinationAccess=access;
    if(write) {
        state.writerStage=stages;state.writerAccess=access;
        state.readerStages=state.visibleStages=0;
    } else {
        state.readerStages|=stages;
        state.visibleStages|=stages;
    }
    state.layout=layout;
    return result;
}
} // namespace RHI
