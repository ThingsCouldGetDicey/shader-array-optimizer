#include "shaders.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>
#define CK(x)                                                                  \
  do {                                                                         \
    VkResult r_ = (x);                                                         \
    if (r_ != VK_SUCCESS) {                                                    \
      fprintf(stderr, "FAIL %d %d\n", __LINE__, r_);                           \
      return 1;                                                                \
    }                                                                          \
  } while (0)
static uint32_t memtype(VkPhysicalDevice p, uint32_t bits,
                        VkMemoryPropertyFlags flags) {
  VkPhysicalDeviceMemoryProperties m;
  vkGetPhysicalDeviceMemoryProperties(p, &m);
  for (uint32_t i = 0; i < m.memoryTypeCount; i++)
    if ((bits & (1u << i)) && (m.memoryTypes[i].propertyFlags & flags) == flags)
      return i;
  abort();
}
static void transition(VkCommandBuffer c, VkImage im, VkImageLayout old,
                       VkImageLayout next, VkPipelineStageFlags src,
                       VkPipelineStageFlags dst, VkAccessFlags sa,
                       VkAccessFlags da) {
  VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  b.srcAccessMask = sa;
  b.dstAccessMask = da;
  b.oldLayout = old;
  b.newLayout = next;
  b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.image = im;
  b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdPipelineBarrier(c, src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
}
static VkShaderModule shader(VkDevice d, const unsigned char *p, size_t n) {
  std::vector<uint32_t> words(n / 4);
  memcpy(words.data(), p, n);
  VkShaderModuleCreateInfo i{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  i.codeSize = n;
  i.pCode = words.data();
  VkShaderModule m;
  if (vkCreateShaderModule(d, &i, nullptr, &m) != VK_SUCCESS)
    abort();
  return m;
}
static std::vector<unsigned char> file(const char *p) {
  std::ifstream f(p, std::ios::binary | std::ios::ate);
  auto n = f.tellg();
  if (n < 20 || n % 4)
    abort();
  std::vector<unsigned char> r((size_t)n);
  f.seekg(0);
  f.read((char *)r.data(), n);
  if (!f)
    abort();
  return r;
}
int main(int argc, char **argv) {
  if (argc != 3 && argc != 4) {
    fprintf(stderr, "Usage: shader-array-bench original.spv candidate.spv "
                    "[device-index]\n");
    return 2;
  }
  auto input0 = file(argv[1]), input1 = file(argv[2]);
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = "Shader array comparison";
  app.apiVersion = VK_API_VERSION_1_3;
  VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  ii.pApplicationInfo = &app;
  VkInstance instance;
  CK(vkCreateInstance(&ii, nullptr, &instance));
  uint32_t count = 0;
  CK(vkEnumeratePhysicalDevices(instance, &count, nullptr));
  std::vector<VkPhysicalDevice> devs(count);
  CK(vkEnumeratePhysicalDevices(instance, &count, devs.data()));
  unsigned long selected = 0;
  if (argc == 4) {
    char *end = nullptr;
    selected = strtoul(argv[3], &end, 10);
    if (!end || end == argv[3] || *end || selected >= count) {
      fprintf(stderr, "Invalid device index.\n");
      vkDestroyInstance(instance, nullptr);
      return 2;
    }
  }
  for (uint32_t i = 0; i < count; i++) {
    VkPhysicalDeviceProperties dp{};
    vkGetPhysicalDeviceProperties(devs[i], &dp);
    fprintf(stderr, "Device %u: %s (vendor 0x%04x)\n", i, dp.deviceName,
            dp.vendorID);
  }
  if (!count) {
    vkDestroyInstance(instance, nullptr);
    return 2;
  }
  VkPhysicalDevice p = devs[selected];
  VkPhysicalDeviceProperties prop{};
  vkGetPhysicalDeviceProperties(p, &prop);
  VkPhysicalDeviceDynamicRenderingFeatures dyn{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES};
  VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures dem{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES};
  dyn.pNext = &dem;
  VkPhysicalDeviceFeatures2 features{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
  features.pNext = &dyn;
  vkGetPhysicalDeviceFeatures2(p, &features);
  VkFormatProperties fmtprops{};
  vkGetPhysicalDeviceFormatProperties(p, VK_FORMAT_R32G32B32A32_SFLOAT,
                                      &fmtprops);
  const VkFormatFeatureFlags needed =
      VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
      VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
      VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
  if (prop.apiVersion < VK_API_VERSION_1_3 || !dyn.dynamicRendering ||
      (fmtprops.optimalTilingFeatures & needed) != needed) {
    fprintf(stderr, "Selected device lacks required Vulkan 1.3 "
                    "rendering/format support.\n");
    vkDestroyInstance(instance, nullptr);
    return 3;
  }
  fprintf(stderr, "Selected GPU %s timestampPeriod %f\n", prop.deviceName,
          prop.limits.timestampPeriod);
  vkGetPhysicalDeviceQueueFamilyProperties(p, &count, nullptr);
  std::vector<VkQueueFamilyProperties> fam(count);
  vkGetPhysicalDeviceQueueFamilyProperties(p, &count, fam.data());
  uint32_t family = 0;
  while (family < count && (!(fam[family].queueFlags & VK_QUEUE_GRAPHICS_BIT) ||
                            !fam[family].timestampValidBits))
    family++;
  if (family == count) {
    vkDestroyInstance(instance, nullptr);
    return 3;
  }
  uint32_t timestamp_bits = fam[family].timestampValidBits;
  uint64_t timestamp_mask =
      timestamp_bits == 64 ? UINT64_MAX : ((uint64_t(1) << timestamp_bits) - 1);
  float priority = 1;
  VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  qi.queueFamilyIndex = family;
  qi.queueCount = 1;
  qi.pQueuePriorities = &priority;
  VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  di.pNext = &dyn;
  di.queueCreateInfoCount = 1;
  di.pQueueCreateInfos = &qi;
  VkDevice d;
  CK(vkCreateDevice(p, &di, nullptr, &d));
  VkQueue q;
  vkGetDeviceQueue(d, family, 0, &q);
  VkFormat fmt = VK_FORMAT_R32G32B32A32_SFLOAT;
  VkImageCreateInfo imc{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  imc.imageType = VK_IMAGE_TYPE_2D;
  imc.format = fmt;
  imc.extent = {960, 540, 1};
  imc.mipLevels = imc.arrayLayers = 1;
  imc.samples = VK_SAMPLE_COUNT_1_BIT;
  imc.tiling = VK_IMAGE_TILING_OPTIMAL;
  imc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
              VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  VkImage im;
  CK(vkCreateImage(d, &imc, nullptr, &im));
  VkMemoryRequirements mr;
  vkGetImageMemoryRequirements(d, im, &mr);
  VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ma.allocationSize = mr.size;
  ma.memoryTypeIndex =
      memtype(p, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  VkDeviceMemory imm;
  CK(vkAllocateMemory(d, &ma, nullptr, &imm));
  CK(vkBindImageMemory(d, im, imm, 0));
  VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  vi.image = im;
  vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
  vi.format = fmt;
  vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  VkImageView view;
  CK(vkCreateImageView(d, &vi, nullptr, &view));
  VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bi.size = 960 * 540 * 16;
  bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  VkBuffer read;
  CK(vkCreateBuffer(d, &bi, nullptr, &read));
  vkGetBufferMemoryRequirements(d, read, &mr);
  ma.allocationSize = mr.size;
  ma.memoryTypeIndex = memtype(p, mr.memoryTypeBits,
                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                   VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  VkDeviceMemory rm;
  CK(vkAllocateMemory(d, &ma, nullptr, &rm));
  CK(vkBindBufferMemory(d, read, rm, 0));
  void *map;
  CK(vkMapMemory(d, rm, 0, VK_WHOLE_SIZE, 0, &map));
  VkBufferCreateInfo uci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  uci.size = 4096;
  uci.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
  VkBuffer uniform;
  CK(vkCreateBuffer(d, &uci, nullptr, &uniform));
  vkGetBufferMemoryRequirements(d, uniform, &mr);
  ma.allocationSize = mr.size;
  ma.memoryTypeIndex = memtype(p, mr.memoryTypeBits,
                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                   VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  VkDeviceMemory um;
  CK(vkAllocateMemory(d, &ma, nullptr, &um));
  CK(vkBindBufferMemory(d, uniform, um, 0));
  void *u;
  CK(vkMapMemory(d, um, 0, 4096, 0, &u));
  for (unsigned i = 0; i < 1024; i++)
    ((float *)u)[i] = float((i * 173 + 19) % 1021) / 1024.f;
  vkUnmapMemory(d, um);
  VkDescriptorSetLayoutBinding ub{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1,
                                  VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo sl{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  sl.bindingCount = 1;
  sl.pBindings = &ub;
  VkDescriptorSetLayout setlayout;
  CK(vkCreateDescriptorSetLayout(d, &sl, nullptr, &setlayout));
  VkDescriptorPoolSize poolsize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1};
  VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  dpi.maxSets = 1;
  dpi.poolSizeCount = 1;
  dpi.pPoolSizes = &poolsize;
  VkDescriptorPool dp;
  CK(vkCreateDescriptorPool(d, &dpi, nullptr, &dp));
  VkDescriptorSetAllocateInfo dai{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  dai.descriptorPool = dp;
  dai.descriptorSetCount = 1;
  dai.pSetLayouts = &setlayout;
  VkDescriptorSet ds;
  CK(vkAllocateDescriptorSets(d, &dai, &ds));
  VkDescriptorBufferInfo db{uniform, 0, 4096};
  VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  wr.dstSet = ds;
  wr.descriptorCount = 1;
  wr.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
  wr.pBufferInfo = &db;
  vkUpdateDescriptorSets(d, 1, &wr, 0, nullptr);
  VkPushConstantRange pc{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4};
  VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  li.setLayoutCount = 1;
  li.pSetLayouts = &setlayout;
  li.pushConstantRangeCount = 1;
  li.pPushConstantRanges = &pc;
  VkPipelineLayout layout;
  CK(vkCreatePipelineLayout(d, &li, nullptr, &layout));
  VkShaderModule vs = shader(d, vs_spv, sizeof(vs_spv)),
                 ps[] = {shader(d, input0.data(), input0.size()),
                         shader(d, input1.data(), input1.size())};
  VkPipeline pipelines[2];
  VkPipelineShaderStageCreateInfo stages[2] = {
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = vs;
  stages[0].pName = "main";
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  VkPipelineVertexInputStateCreateInfo vertex{
      VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo ia{
      VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkViewport viewport{0, 0, 960, 540, 0, 1};
  VkRect2D scissor{{0, 0}, {960, 540}};
  VkPipelineViewportStateCreateInfo vp{
      VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  vp.viewportCount = vp.scissorCount = 1;
  vp.pViewports = &viewport;
  vp.pScissors = &scissor;
  VkPipelineRasterizationStateCreateInfo rast{
      VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rast.polygonMode = VK_POLYGON_MODE_FILL;
  rast.cullMode = VK_CULL_MODE_NONE;
  rast.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  rast.lineWidth = 1;
  VkPipelineMultisampleStateCreateInfo ms{
      VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState ba{};
  ba.blendEnable = VK_TRUE;
  ba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
  ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  ba.colorBlendOp = VK_BLEND_OP_ADD;
  ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
  ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  ba.alphaBlendOp = VK_BLEND_OP_ADD;
  ba.colorWriteMask = 15;
  VkPipelineColorBlendStateCreateInfo bs{
      VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  bs.attachmentCount = 1;
  bs.pAttachments = &ba;
  VkPipelineRenderingCreateInfo pri{
      VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  pri.colorAttachmentCount = 1;
  pri.pColorAttachmentFormats = &fmt;
  VkGraphicsPipelineCreateInfo pi{
      VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  pi.pNext = &pri;
  pi.stageCount = 2;
  pi.pStages = stages;
  pi.pVertexInputState = &vertex;
  pi.pInputAssemblyState = &ia;
  pi.pViewportState = &vp;
  pi.pRasterizationState = &rast;
  pi.pMultisampleState = &ms;
  pi.pColorBlendState = &bs;
  pi.layout = layout;
  for (int h = 0; h < 2; h++) {
    stages[1].module = ps[h];
    stages[1].pName = "main";
    CK(vkCreateGraphicsPipelines(d, VK_NULL_HANDLE, 1, &pi, nullptr,
                                 &pipelines[h]));
  }
  VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pci.queueFamilyIndex = family;
  pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  VkCommandPool pool;
  CK(vkCreateCommandPool(d, &pci, nullptr, &pool));
  VkCommandBufferAllocateInfo cai{
      VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  cai.commandPool = pool;
  cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cai.commandBufferCount = 1;
  VkCommandBuffer c;
  CK(vkAllocateCommandBuffers(d, &cai, &c));
  VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VkFence fence;
  CK(vkCreateFence(d, &fi, nullptr, &fence));
  VkQueryPoolCreateInfo qpi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
  qpi.queryType = VK_QUERY_TYPE_TIMESTAMP;
  qpi.queryCount = 2;
  VkQueryPool qp;
  CK(vkCreateQueryPool(d, &qpi, nullptr, &qp));
  bool first = true;
  int counts[] = {1, 4, 12};
  std::vector<unsigned char> reference(960 * 540 * 16);
  for (int mode = 0; mode < 4; mode++)
    for (int k = 0; k < 3; k++)
      for (int trial = 0; trial < 5; trial++)
        for (int j0 = 0; j0 < 2; j0++) {
          int h = (trial + j0) % 2;
          int n = counts[k];
          void *umap;
          CK(vkMapMemory(d, um, 0, 4096, 0, &umap));
          for (unsigned i = 0; i < 1024; i++)
            ((float *)umap)[i] =
                float((i * (173 + 2 * trial) + 19 + mode * 7) % 1021) / 1024.f;
          vkUnmapMemory(d, um);
          CK(vkResetCommandBuffer(c, 0));
          VkCommandBufferBeginInfo begin{
              VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
          begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
          CK(vkBeginCommandBuffer(c, &begin));
          vkCmdResetQueryPool(c, qp, 0, 2);
          transition(c, im,
                     first ? VK_IMAGE_LAYOUT_UNDEFINED
                           : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     first ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT
                           : VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                     first ? 0 : VK_ACCESS_TRANSFER_READ_BIT,
                     VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
          first = false;
          VkRenderingAttachmentInfo ai{
              VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
          ai.imageView = view;
          ai.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
          ai.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
          ai.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
          VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
          ri.renderArea = scissor;
          ri.layerCount = 1;
          ri.colorAttachmentCount = 1;
          ri.pColorAttachments = &ai;
          vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 0);
          vkCmdBeginRendering(c, &ri);
          vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines[h]);
          vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0,
                                  1, &ds, 0, nullptr);
          vkCmdPushConstants(c, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4,
                             &mode);
          for (int j = 0; j < n; j++) {
            vkCmdDraw(c, 3, 1, 0, 0);
          }
          vkCmdEndRendering(c);
          vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 1);
          transition(c, im, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                     VK_ACCESS_TRANSFER_READ_BIT);
          VkBufferImageCopy copy{};
          copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
          copy.imageOffset = {0, 0, 0};
          copy.imageExtent = {960, 540, 1};
          vkCmdCopyImageToBuffer(c, im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                 read, 1, &copy);
          CK(vkEndCommandBuffer(c));
          VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
          si.commandBufferCount = 1;
          si.pCommandBuffers = &c;
          CK(vkResetFences(d, 1, &fence));
          CK(vkQueueSubmit(q, 1, &si, fence));
          CK(vkWaitForFences(d, 1, &fence, VK_TRUE, 15000000000ull));
          uint64_t t[2];
          CK(vkGetQueryPoolResults(d, qp, 0, 2, sizeof(t), t, 8,
                                   VK_QUERY_RESULT_64_BIT |
                                       VK_QUERY_RESULT_WAIT_BIT));
          auto *pix = (unsigned char *)map;
          if (j0 == 0)
            memcpy(reference.data(), pix, reference.size());
          else if (memcmp(reference.data(), pix, reference.size())) {
            fprintf(stderr, "Mismatch mode %d layers %d trial %d\n", mode, n,
                    trial);
            return 11;
          }
          printf("%d,%d,%d,%d,%.6f\n", mode, n, trial, h,
                 double((t[1] - t[0]) & timestamp_mask) *
                     prop.limits.timestampPeriod / 1e6);
          fflush(stdout);
        }
  vkDeviceWaitIdle(d);
  vkDestroyQueryPool(d, qp, nullptr);
  vkDestroyFence(d, fence, nullptr);
  vkDestroyCommandPool(d, pool, nullptr);
  for (auto p : pipelines)
    vkDestroyPipeline(d, p, nullptr);
  for (auto sh : ps)
    vkDestroyShaderModule(d, sh, nullptr);
  vkDestroyShaderModule(d, vs, nullptr);
  vkDestroyPipelineLayout(d, layout, nullptr);
  vkDestroyDescriptorPool(d, dp, nullptr);
  vkDestroyDescriptorSetLayout(d, setlayout, nullptr);
  vkDestroyBuffer(d, uniform, nullptr);
  vkFreeMemory(d, um, nullptr);
  vkUnmapMemory(d, rm);
  vkDestroyBuffer(d, read, nullptr);
  vkFreeMemory(d, rm, nullptr);
  vkDestroyImageView(d, view, nullptr);
  vkDestroyImage(d, im, nullptr);
  vkFreeMemory(d, imm, nullptr);
  vkDestroyDevice(d, nullptr);
  vkDestroyInstance(instance, nullptr);
  return 0;
}
