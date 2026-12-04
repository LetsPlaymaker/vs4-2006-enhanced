# Run as SDL3's PATCH_COMMAND (cmake -P, in SDL's source folder): one change
# to SDL 3.4.16's Vulkan backend (zlib licence: altered, marked as such in
# THIRD-PARTY-NOTICES.md).
#
# VULKAN_BindGraphicsPipeline marked all four descriptor sets of the pass as
# needing new ones at each pipeline bind, even when the pipeline before it
# had the same resource layout (the same VkPipelineLayout, which SDL caches
# by its counts of samplers and buffers). The game changes pipelines at
# almost every draw (~1,000 a frame), and each change then cost new
# descriptor sets, their writes and binds: under Proton each a call through
# Wine's Vulkan layer. Descriptor sets bound under a compatible pipeline
# layout stay bound and valid, so with the same layout nothing is marked.
# The pictures are the same, bit for bit; the renderer's work a frame is
# about a quarter less (PC).

set(file "src/gpu/vulkan/SDL_gpu_vulkan.c")
file(READ "${file}" text)
if(text MATCHES "VS4E: same resource layout")
  return()  # done before
endif()

set(old1 [=[    VulkanGraphicsPipeline *pipeline = (VulkanGraphicsPipeline *)graphicsPipeline;

    renderer->vkCmdBindPipeline(]=])
set(new1 [=[    VulkanGraphicsPipeline *pipeline = (VulkanGraphicsPipeline *)graphicsPipeline;
    VulkanGraphicsPipeline *previous = vulkanCommandBuffer->currentGraphicsPipeline;

    renderer->vkCmdBindPipeline(]=])
set(old2 [=[    // Mark bindings as needed
    vulkanCommandBuffer->needNewVertexResourceDescriptorSet = true;
    vulkanCommandBuffer->needNewFragmentResourceDescriptorSet = true;
    vulkanCommandBuffer->needNewVertexUniformDescriptorSet = true;
    vulkanCommandBuffer->needNewFragmentUniformDescriptorSet = true;
    vulkanCommandBuffer->needNewVertexUniformOffsets = true;
    vulkanCommandBuffer->needNewFragmentUniformOffsets = true;
}]=])
set(new2 [=[    // Mark bindings as needed. VS4E: same resource layout as the pipeline
    // before it in this pass (the same VkPipelineLayout): its descriptor sets
    // stay bound and valid, nothing to mark.
    if (previous == NULL || previous->resourceLayout != pipeline->resourceLayout) {
        vulkanCommandBuffer->needNewVertexResourceDescriptorSet = true;
        vulkanCommandBuffer->needNewFragmentResourceDescriptorSet = true;
        vulkanCommandBuffer->needNewVertexUniformDescriptorSet = true;
        vulkanCommandBuffer->needNewFragmentUniformDescriptorSet = true;
        vulkanCommandBuffer->needNewVertexUniformOffsets = true;
        vulkanCommandBuffer->needNewFragmentUniformOffsets = true;
    }
}]=])

foreach(i 1 2)
  # This file may have been checked out with CRLF; SDL's source has LF.
  string(REPLACE "\r\n" "\n" old${i} "${old${i}}")
  string(REPLACE "\r\n" "\n" new${i} "${new${i}}")
  string(FIND "${text}" "${old${i}}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "sdl3_patch.cmake: ${file} is not as expected (part ${i}); is it SDL 3.4.16?")
  endif()
  string(REPLACE "${old${i}}" "${new${i}}" text "${text}")
endforeach()
file(WRITE "${file}" "${text}")
