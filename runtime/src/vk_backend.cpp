// Backend de rasterizado en Vulkan + ventana SDL3.
//
// Cada framebuffer de la PSP (dirección en VRAM) tiene un destino propio en la GPU, de
// (stride x 512) * escala píxeles: la "resolución interna" configurable. El frontend entrega
// vértices ya transformados, así que acá solo hay rasterizado, mezcla, profundidad y presentación.
// Mismo código en PC y Android (Vulkan 1.1, sin extensiones raras).
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include "volk.h"
#include "gpu_driver.h"
#include <atomic>
#ifdef __ANDROID__
#include <android/native_window.h>
#include <vulkan/vulkan_android.h>
#endif
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include "ge.h"
#include "input.h"
#include <algorithm>
#include <cstdlib>
#include <functional>
#include <unordered_map>
#include <vector>

namespace rt::ge {

VideoOptions g_video;
void (*g_screen_overlay)(Pass& p, uint32_t W, uint32_t H) = nullptr;
bool (*g_event_hook)(const ::SDL_Event& e) = nullptr;
void config_save();

namespace {

const uint32_t kVS[] =
#include "ge.vert.inc"
;
const uint32_t kFS[] =
#include "ge.frag.inc"
;

constexpr int kFrames = 2;
constexpr uint32_t kPspW = 480, kPspH = 272;

// El primer error de Vulkan queda guardado para mostrárselo al usuario en vez de una pantalla negra.
std::string g_vk_error;
void vk_fail(const std::string& what) {
    LOGE("vk", "%s", what.c_str());
    if (g_vk_error.empty()) g_vk_error = what;
}
#define VKCHECK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { vk_fail(std::string(#x).substr(0, std::string(#x).find('(')) + " failed (" + std::to_string((int)r_) + ")"); LOGE("vk", "  en %s:%d", __FILE__, __LINE__); } } while (0)

bool g_active = false;
SDL_Window* g_win = nullptr;
VkInstance g_inst;
VkDebugUtilsMessengerEXT g_dbg = VK_NULL_HANDLE;
VkSurfaceKHR g_surf;
VkPhysicalDevice g_pdev;
VkPhysicalDeviceProperties g_props;
VkPhysicalDeviceMemoryProperties g_memprops;
VkDevice g_dev;
VkQueue g_queue;
uint32_t g_qfam = 0;
VkFormat g_depth_fmt = VK_FORMAT_UNDEFINED;
bool g_depth_clamp = false;
std::string g_driver_name, g_driver_note;   // driver propio en uso; aviso para el menú

VkSwapchainKHR g_swap = VK_NULL_HANDLE;
[[maybe_unused]] VkFormat g_swap_fmt;
VkExtent2D g_swap_ext{0, 0};
std::vector<VkImage> g_swap_imgs;
std::vector<VkSemaphore> g_render_done;
bool g_swap_dirty = true;

VkRenderPass g_rpass;
VkDescriptorSetLayout g_dsl;
VkPipelineLayout g_playout;
VkShaderModule g_vs, g_fs;
VkDescriptorPool g_dpool;
VkSampler g_samplers[8];
VkCommandPool g_oneshot_pool;

struct Buf { VkBuffer b = VK_NULL_HANDLE; VkDeviceMemory m = VK_NULL_HANDLE; uint8_t* map = nullptr; VkDeviceSize size = 0, used = 0; };
struct Frame {
    VkCommandPool pool; VkCommandBuffer cmd; VkFence fence; VkSemaphore acquired;
    Buf vb, staging;
    bool recording = false;
};
Frame g_frames[kFrames];
int g_fi = 0;
uint64_t g_frame_serial = 0;     // cuadros grabados
uint64_t g_present_count = 0;
std::vector<std::pair<uint64_t, std::function<void()>>> g_deletions;

struct Image { VkImage img = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE; VkImageView view = VK_NULL_HANDLE; };

struct Target {
    uint32_t fb, stride; int scale;
    uint32_t w, h;
    Image color, depth;
    VkFramebuffer fbo;
    uint64_t last_draw = 0;
};
std::unordered_map<uint32_t, Target*> g_targets;

struct VkTex { Image im; VkDescriptorSet sets[8] = {}; uint64_t version = 0; uint32_t w = 0, h = 0; };
VkTex g_white;

Image g_vram;                    // framebuffer escrito por la CPU (videos, pantallas de carga)
std::vector<uint32_t> g_vram_rgba;

// Para capturas: lo último que se presentó.
VkImage g_last_src = VK_NULL_HANDLE;
VkImageLayout g_last_layout;
uint32_t g_last_w = 0, g_last_h = 0;

struct PipeHash {
    size_t operator()(const PipeKey& k) const {
        uint64_t h = 1469598103934665603ull;
        const uint8_t* p = (const uint8_t*)&k;
        for (size_t i = 0; i < sizeof k; i++) h = (h ^ p[i]) * 1099511628211ull;
        return (size_t)h;
    }
};
std::unordered_map<PipeKey, VkPipeline, PipeHash> g_pipes;

// ---------------- utilidades ----------------
uint32_t find_mem(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < g_memprops.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (g_memprops.memoryTypes[i].propertyFlags & want) == want) return i;
    LOGE("vk", "no hay tipo de memoria 0x%X para bits 0x%X", want, bits);
    return 0;
}

Buf make_buf(VkDeviceSize size, VkBufferUsageFlags usage) {
    Buf b; b.size = size;
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size = size; ci.usage = usage; ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VKCHECK(vkCreateBuffer(g_dev, &ci, nullptr, &b.b));
    VkMemoryRequirements mr; vkGetBufferMemoryRequirements(g_dev, b.b, &mr);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = mr.size;
    ai.memoryTypeIndex = find_mem(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VKCHECK(vkAllocateMemory(g_dev, &ai, nullptr, &b.m));
    VKCHECK(vkBindBufferMemory(g_dev, b.b, b.m, 0));
    VKCHECK(vkMapMemory(g_dev, b.m, 0, VK_WHOLE_SIZE, 0, (void**)&b.map));
    return b;
}
void destroy_buf(Buf& b) {
    if (!b.b) return;
    vkUnmapMemory(g_dev, b.m); vkDestroyBuffer(g_dev, b.b, nullptr); vkFreeMemory(g_dev, b.m, nullptr);
    b = Buf{};
}

Image make_image(uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage, VkImageAspectFlags aspect) {
    Image im;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D; ci.format = fmt; ci.extent = {w, h, 1};
    ci.mipLevels = 1; ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL; ci.usage = usage; ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VKCHECK(vkCreateImage(g_dev, &ci, nullptr, &im.img));
    VkMemoryRequirements mr; vkGetImageMemoryRequirements(g_dev, im.img, &mr);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = mr.size; ai.memoryTypeIndex = find_mem(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VKCHECK(vkAllocateMemory(g_dev, &ai, nullptr, &im.mem));
    VKCHECK(vkBindImageMemory(g_dev, im.img, im.mem, 0));
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = im.img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = fmt;
    vi.subresourceRange = {aspect, 0, 1, 0, 1};
    VKCHECK(vkCreateImageView(g_dev, &vi, nullptr, &im.view));
    return im;
}
void destroy_image(Image& im) {
    if (im.view) vkDestroyImageView(g_dev, im.view, nullptr);
    if (im.img) vkDestroyImage(g_dev, im.img, nullptr);
    if (im.mem) vkFreeMemory(g_dev, im.mem, nullptr);
    im = Image{};
}

// Barrera amplia (simple y correcta; el costo es irrelevante a esta escala).
void barrier(VkCommandBuffer cmd, VkImage img, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = from; b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img; b.subresourceRange = {aspect, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void defer(std::function<void()> fn) { g_deletions.emplace_back(g_frame_serial, std::move(fn)); }

void one_shot(const std::function<void(VkCommandBuffer)>& rec) {
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = g_oneshot_pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
    VkCommandBuffer cmd; VKCHECK(vkAllocateCommandBuffers(g_dev, &ai, &cmd));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);
    rec(cmd);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
    VKCHECK(vkQueueSubmit(g_queue, 1, &si, VK_NULL_HANDLE));
    vkQueueWaitIdle(g_queue);
    vkFreeCommandBuffers(g_dev, g_oneshot_pool, 1, &cmd);
}

// ---------------- swapchain ----------------
#ifdef __ANDROID__
// Al salir de la app (otra pantalla encima, el selector de archivos, el inicio) Android destruye la ventana:
// mientras tanto no se presenta nada y, al volver, la superficie se crea de nuevo sobre la ventana nueva.
std::atomic<bool> g_background{false}, g_new_surface{false};
bool SDLCALL app_events(void*, SDL_Event* e) {
    if (e->type == SDL_EVENT_WILL_ENTER_BACKGROUND || e->type == SDL_EVENT_DID_ENTER_BACKGROUND) g_background = true;
    else if (e->type == SDL_EVENT_DID_ENTER_FOREGROUND) { g_new_surface = true; g_background = false; }
    return true;
}
VkResult create_android_surface() {
    auto win = (ANativeWindow*)SDL_GetPointerProperty(SDL_GetWindowProperties(g_win), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr);
    auto create = (PFN_vkCreateAndroidSurfaceKHR)vkGetInstanceProcAddr(g_inst, "vkCreateAndroidSurfaceKHR");
    if (!win || !create) return VK_ERROR_INITIALIZATION_FAILED;
    VkAndroidSurfaceCreateInfoKHR si{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    si.window = win;
    return create(g_inst, &si, nullptr, &g_surf);
}
void create_swapchain();
void destroy_swapchain();
// Superficie nueva tras volver a la app; false si la ventana todavía no está lista (se reintenta).
bool recreate_surface() {
    vkDeviceWaitIdle(g_dev);
    destroy_swapchain();
    if (g_surf) { vkDestroySurfaceKHR(g_inst, g_surf, nullptr); g_surf = VK_NULL_HANDLE; }
    if (create_android_surface() != VK_SUCCESS) return false;
    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_pdev, g_surf, &caps) != VK_SUCCESS || caps.currentExtent.width == 0) return false;
    create_swapchain();
    LOGI("vk", "superficie nueva al volver a la app");
    return true;
}
#endif

void destroy_swapchain() {
    for (auto s : g_render_done) vkDestroySemaphore(g_dev, s, nullptr);
    g_render_done.clear();
    if (g_swap) vkDestroySwapchainKHR(g_dev, g_swap, nullptr);
    g_swap = VK_NULL_HANDLE; g_swap_imgs.clear();
}

#ifdef __ANDROID__
constexpr bool kIgnoreSuboptimal = true;   // con IDENTITY en horizontal siempre es "subóptimo": no rehacer
#else
constexpr bool kIgnoreSuboptimal = false;
#endif

void create_swapchain() {
    vkDeviceWaitIdle(g_dev);
    destroy_swapchain();
    g_swap_dirty = false;
    VkSurfaceCapabilitiesKHR caps;
    VKCHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_pdev, g_surf, &caps));
    VkExtent2D ext = caps.currentExtent;
    if (ext.width == 0xFFFFFFFFu) {
        int w, h; SDL_GetWindowSizeInPixels(g_win, &w, &h);
        ext = {(uint32_t)w, (uint32_t)h};
    }
#ifdef __ANDROID__
    // Los teléfonos son verticales de fábrica y currentExtent no siempre viene en la orientación
    // actual (en algunos equipos queda vertical aunque la app esté en horizontal). La imagen se pide
    // sin rotar (IDENTITY) con el tamaño real de la ventana y el compositor la rota.
    {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(g_win, &w, &h);
        if (w > 0 && h > 0) ext = {(uint32_t)w, (uint32_t)h};
    }
    LOGI("vk", "superficie: actual %ux%u, transformación 0x%X", caps.currentExtent.width, caps.currentExtent.height, (unsigned)caps.currentTransform);
#endif
    g_swap_ext = ext;
    if (ext.width == 0 || ext.height == 0) return;   // minimizada
    uint32_t n = 0; vkGetPhysicalDeviceSurfaceFormatsKHR(g_pdev, g_surf, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(n); vkGetPhysicalDeviceSurfaceFormatsKHR(g_pdev, g_surf, &n, fmts.data());
    VkSurfaceFormatKHR sf = fmts[0];
    for (auto& f : fmts) if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { sf = f; break; }
    g_swap_fmt = sf.format;
    {
        VkFormatProperties fp; vkGetPhysicalDeviceFormatProperties(g_pdev, sf.format, &fp);
        LOGI("vk", "pantalla: formato %d, usos 0x%X, copia destino %d, transformaciones 0x%X, alfa 0x%X, imágenes %u-%u",
             (int)sf.format, caps.supportedUsageFlags, !!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT),
             caps.supportedTransforms, caps.supportedCompositeAlpha, caps.minImageCount, caps.maxImageCount);
        if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) || !(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT))
            vk_fail("this GPU driver can't copy images to the screen (no TRANSFER_DST/BLIT_DST on the swapchain)");
    }
    vkGetPhysicalDeviceSurfacePresentModesKHR(g_pdev, g_surf, &n, nullptr);
    std::vector<VkPresentModeKHR> modes(n); vkGetPhysicalDeviceSurfacePresentModesKHR(g_pdev, g_surf, &n, modes.data());
    VkPresentModeKHR pm = VK_PRESENT_MODE_FIFO_KHR;
    if (!g_video.vsync) {
        for (auto m : modes) if (m == VK_PRESENT_MODE_MAILBOX_KHR) pm = m;
        if (pm == VK_PRESENT_MODE_FIFO_KHR) for (auto m : modes) if (m == VK_PRESENT_MODE_IMMEDIATE_KHR) pm = m;
    }
    uint32_t count = caps.minImageCount + 1;
    if (caps.maxImageCount && count > caps.maxImageCount) count = caps.maxImageCount;
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = g_surf; ci.minImageCount = count; ci.imageFormat = sf.format; ci.imageColorSpace = sf.colorSpace;
    ci.imageExtent = ext; ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
#ifdef __ANDROID__
    ci.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;
#else
    ci.preTransform = caps.currentTransform;
#endif
    // el primer modo de alfa que el driver acepte (algunos Mali no ofrecen OPAQUE)
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    for (VkCompositeAlphaFlagBitsKHR a : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
                                          VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR})
        if (caps.supportedCompositeAlpha & a) { ci.compositeAlpha = a; break; }
    ci.presentMode = pm; ci.clipped = VK_TRUE;
    VKCHECK(vkCreateSwapchainKHR(g_dev, &ci, nullptr, &g_swap));
    vkGetSwapchainImagesKHR(g_dev, g_swap, &n, nullptr);
    g_swap_imgs.resize(n); vkGetSwapchainImagesKHR(g_dev, g_swap, &n, g_swap_imgs.data());
    g_render_done.resize(n);
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (auto& s : g_render_done) vkCreateSemaphore(g_dev, &si, nullptr, &s);
    LOGI("vk", "swapchain %ux%u, %u imágenes, modo %d", ext.width, ext.height, n, (int)pm);
}

// ---------------- pipelines ----------------
VkBlendFactor ge_factor(int f, bool is_src, int fix_kind) {
    switch (f) {
        case 0: return is_src ? VK_BLEND_FACTOR_DST_COLOR : VK_BLEND_FACTOR_SRC_COLOR;
        case 1: return is_src ? VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR : VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case 2: case 6: return VK_BLEND_FACTOR_SRC_ALPHA;        // DOUBLE_*: aproximado por ahora
        case 3: case 7: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case 4: case 8: return VK_BLEND_FACTOR_DST_ALPHA;
        case 5: case 9: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        default:
            if (fix_kind == 1) return VK_BLEND_FACTOR_ONE;
            if (fix_kind == 2) return VK_BLEND_FACTOR_ZERO;
            return is_src ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_CONSTANT_COLOR;  // FIXA se aplica en el shader
    }
}

VkPipeline get_pipe(const PipeKey& k) {
    auto it = g_pipes.find(k);
    if (it != g_pipes.end()) return it->second;
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = g_vs; st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = g_fs; st[1].pName = "main";
    VkVertexInputBindingDescription bind{0, sizeof(Vtx), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[4] = {
        {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vtx, pos)},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vtx, uv)},
        {2, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(Vtx, col)},
        {3, 0, VK_FORMAT_R32_SFLOAT, offsetof(Vtx, fog)},
    };
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &bind;
    vi.vertexAttributeDescriptionCount = 4; vi.pVertexAttributeDescriptions = attrs;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = k.topo == 0 ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST : k.topo == 1 ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.depthClampEnable = g_depth_clamp; rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;   // el descarte de caras lo hace el frontend
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    static const VkCompareOp cmp[8] = {VK_COMPARE_OP_NEVER, VK_COMPARE_OP_ALWAYS, VK_COMPARE_OP_EQUAL, VK_COMPARE_OP_NOT_EQUAL,
                                       VK_COMPARE_OP_LESS, VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_GREATER, VK_COMPARE_OP_GREATER_OR_EQUAL};
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = k.depth_test; ds.depthWriteEnable = k.depth_test && k.depth_write;
    ds.depthCompareOp = cmp[k.depth_func & 7];
    if (k.stencil && g_depth_fmt != VK_FORMAT_D32_SFLOAT) {
        static const VkStencilOp sop[8] = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_ZERO, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_INVERT,
                                           VK_STENCIL_OP_INCREMENT_AND_CLAMP, VK_STENCIL_OP_DECREMENT_AND_CLAMP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP};
        ds.stencilTestEnable = VK_TRUE;
        ds.front.failOp = sop[k.st_fail & 7]; ds.front.depthFailOp = sop[k.st_zfail & 7]; ds.front.passOp = sop[k.st_zpass & 7];
        ds.front.compareOp = cmp[k.st_func & 7];
        ds.back = ds.front;
    }
    VkPipelineColorBlendAttachmentState ba{};
    ba.colorWriteMask = k.color_mask & 0xF;
    if (k.blend) {
        static const VkBlendOp ops[8] = {VK_BLEND_OP_ADD, VK_BLEND_OP_SUBTRACT, VK_BLEND_OP_REVERSE_SUBTRACT, VK_BLEND_OP_MIN,
                                         VK_BLEND_OP_MAX, VK_BLEND_OP_ADD, VK_BLEND_OP_ADD, VK_BLEND_OP_ADD};
        ba.blendEnable = VK_TRUE;
        ba.srcColorBlendFactor = ge_factor(k.blend_src, true, k.fix_a);
        ba.dstColorBlendFactor = ge_factor(k.blend_dst, false, k.fix_b);
        ba.colorBlendOp = ops[k.blend_eq & 7];
        ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE; ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        ba.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1; cb.pAttachments = &ba;
    VkDynamicState dyn[6] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS,
                             VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 6; dy.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    ci.stageCount = 2; ci.pStages = st; ci.pVertexInputState = &vi; ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp; ci.pRasterizationState = &rs; ci.pMultisampleState = &ms; ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb; ci.pDynamicState = &dy; ci.layout = g_playout; ci.renderPass = g_rpass;
    VkPipeline p = VK_NULL_HANDLE;
    VKCHECK(vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &ci, nullptr, &p));
    g_pipes[k] = p;
    LOGD("vk", "pipeline nuevo #%zu (topo %d blend %d %d/%d eq %d z %d/%d/%d mask %X)", g_pipes.size(), k.topo, k.blend,
         k.blend_src, k.blend_dst, k.blend_eq, k.depth_test, k.depth_func, k.depth_write, k.color_mask);
    return p;
}

// ---------------- cuadros ----------------
VkDeviceSize alloc_in(Buf& b, VkDeviceSize n, VkBufferUsageFlags usage, VkDeviceSize align = 16) {
    VkDeviceSize off = (b.used + align - 1) & ~(align - 1);
    if (!b.b || off + n > b.size) {
        if (b.b) { Buf old = b; defer([old]() mutable { destroy_buf(old); }); }
        b = make_buf(std::max<VkDeviceSize>(b.size * 2, std::max<VkDeviceSize>(n, 4u << 20)), usage);
        off = 0;
    }
    b.used = off + n;
    return off;
}

void tex_cache_sweep();
Frame& begin_frame() {
    Frame& f = g_frames[g_fi];
    if (f.recording) return f;
    vkWaitForFences(g_dev, 1, &f.fence, VK_TRUE, UINT64_MAX);
    vkResetFences(g_dev, 1, &f.fence);
    g_frame_serial++;
    tex_cache_sweep();
    // Lo marcado para borrar hace >= kFrames cuadros ya no lo usa ninguna GPU en vuelo.
    auto it = std::stable_partition(g_deletions.begin(), g_deletions.end(),
                                    [](auto& d) { return d.first + kFrames > g_frame_serial; });
    for (auto j = it; j != g_deletions.end(); ++j) j->second();
    g_deletions.erase(it, g_deletions.end());
    vkResetCommandPool(g_dev, f.pool, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f.cmd, &bi);
    f.vb.used = f.staging.used = 0;
    f.recording = true;
    return f;
}

void destroy_target(Target* t) {
    vkDestroyFramebuffer(g_dev, t->fbo, nullptr);
    destroy_image(t->color); destroy_image(t->depth);
    delete t;
}

uint32_t g_screen_h = 0;   // alto del destino de pantalla (kScreenFb), puesto en backend_present
Target* get_target(VkCommandBuffer cmd, uint32_t fb, uint32_t stride) {
    const bool screen = fb == kScreenFb;
    int scale = screen ? 1 : g_video.render_scale;
    const uint32_t th = screen ? g_screen_h : kTargetH * scale;
    auto it = g_targets.find(fb);
    if (it != g_targets.end()) {
        if (it->second->stride == stride && it->second->scale == scale && it->second->h == th) return it->second;
        Target* old = it->second; defer([old] { destroy_target(old); });
        g_targets.erase(it);
    }
    Target* t = new Target{fb, stride, scale, stride * scale, th, {}, {}, VK_NULL_HANDLE, 0};
    t->color = make_image(t->w, t->h, VK_FORMAT_R8G8B8A8_UNORM,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT);
    VkImageAspectFlags da = VK_IMAGE_ASPECT_DEPTH_BIT | (g_depth_fmt == VK_FORMAT_D32_SFLOAT ? 0 : VK_IMAGE_ASPECT_STENCIL_BIT);
    t->depth = make_image(t->w, t->h, g_depth_fmt, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, da);
    VkImageView views[2] = {t->color.view, t->depth.view};
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass = g_rpass; fi.attachmentCount = 2; fi.pAttachments = views; fi.width = t->w; fi.height = t->h; fi.layers = 1;
    VKCHECK(vkCreateFramebuffer(g_dev, &fi, nullptr, &t->fbo));
    barrier(cmd, t->color.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearColorValue cc{}; VkImageSubresourceRange cr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cmd, t->color.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &cr);
    barrier(cmd, t->color.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    barrier(cmd, t->depth.img, da, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearDepthStencilValue dc{0.0f, 0}; VkImageSubresourceRange dr{da, 0, 1, 0, 1};
    vkCmdClearDepthStencilImage(cmd, t->depth.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &dc, 1, &dr);
    barrier(cmd, t->depth.img, da, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    g_targets[fb] = t;
    if (!screen)     LOGI("vk", "destino nuevo fb=0x%08X stride=%u -> %ux%u (escala %d)", fb, stride, t->w, t->h, scale);
    return t;
}

VkDescriptorSet get_set(VkTex* vt, int samp) {
    if (vt->sets[samp]) return vt->sets[samp];
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = g_dpool; ai.descriptorSetCount = 1; ai.pSetLayouts = &g_dsl;
    VKCHECK(vkAllocateDescriptorSets(g_dev, &ai, &vt->sets[samp]));
    VkDescriptorImageInfo ii{g_samplers[samp], vt->im.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = vt->sets[samp]; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &ii;
    vkUpdateDescriptorSets(g_dev, 1, &w, 0, nullptr);
    return vt->sets[samp];
}

void destroy_vktex(VkTex* vt) {
    for (auto& s : vt->sets) if (s) vkFreeDescriptorSets(g_dev, g_dpool, 1, &s);
    destroy_image(vt->im);
    delete vt;
}

void upload_rgba(VkCommandBuffer cmd, Frame& f, VkImage img, const uint32_t* rgba, uint32_t w, uint32_t h, VkImageLayout from, VkImageLayout to) {
    VkDeviceSize n = (VkDeviceSize)w * h * 4;
    VkDeviceSize off = alloc_in(f.staging, n, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    memcpy(f.staging.map + off, rgba, n);
    barrier(cmd, img, VK_IMAGE_ASPECT_COLOR_BIT, from, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy c{};
    c.bufferOffset = off; c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; c.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(cmd, f.staging.b, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    barrier(cmd, img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, to);
}

// ---- Caché de texturas por contenido ----
// El juego reusa sin parar las mismas direcciones con contenidos distintos (paletas, texturas que
// se cargan en la VRAM por turnos): una misma dirección cambia cientos de veces por segundo. Por eso
// las imágenes de Vulkan se guardan por CONTENIDO (hash + tamaño): cada textura distinta se decodifica,
// y sube una sola vez, y después se reusa. Se liberan las que no se usan hace un rato.
struct TexCacheEnt { VkTex* vt; uint64_t last_used; };
std::unordered_map<uint64_t, TexCacheEnt> g_tex_cache;
size_t g_tex_cache_bytes = 0;

size_t vktex_bytes(const VkTex* vt) { return (size_t)vt->w * vt->h * 4; }

// Libera lo que no se usó en los últimos cuadros si el caché pasa del límite (y lo muy viejo siempre).
void tex_cache_sweep() {
#ifdef __ANDROID__
    const size_t kLimit = 128u << 20;
#else
    const size_t kLimit = 256u << 20;
#endif
    if (g_frame_serial % 60) return;
    for (auto it = g_tex_cache.begin(); it != g_tex_cache.end();) {
        uint64_t age = g_frame_serial - it->second.last_used;
        if (age > 3600 || (g_tex_cache_bytes > kLimit && age > 120)) {
            VkTex* vt = it->second.vt;
            g_tex_cache_bytes -= vktex_bytes(vt);
            defer([vt] { destroy_vktex(vt); });
            it = g_tex_cache.erase(it);
        } else ++it;
    }
}

// Texturas del juego en la GPU, tal cual las decodificó la PSP (sin escalar ni filtrar de más).
// Las chicas se guardan por contenido: si el juego vuelve a cargar la misma imagen no se sube de nuevo.
VkTex* ensure_texture(VkCommandBuffer cmd, Frame& f, Texture* t) {
    const uint64_t key = t->hash ^ ((uint64_t)t->w << 48) ^ ((uint64_t)t->h << 32) ^ 0x9E3779B97F4A7C15ull;
    auto it = g_tex_cache.find(key);
    if (it != g_tex_cache.end()) { it->second.last_used = g_frame_serial; return it->second.vt; }
    if (t->miss_frame != g_frame_serial) {
        t->miss_streak = (g_frame_serial - t->miss_frame <= 4) ? t->miss_streak + 1 : 0;   // los videos alternan entre varias texturas
        t->miss_frame = g_frame_serial;
    }
    const bool per_slot = (uint64_t)t->w * t->h > 256u * 256u || t->miss_streak >= 3;
    if (per_slot) {
        // Videos y fondos grandes: cambian en cada cuadro, así que van sin caché, con una sola imagen
        // por dirección que se reescribe.
        VkTex* vt = (VkTex*)t->backend;
        if (vt && vt->version == t->version) return vt;
        if (vt) defer([vt] { destroy_vktex(vt); });
        vt = new VkTex;
        vt->w = t->w; vt->h = t->h; vt->version = t->version;
        vt->im = make_image(t->w, t->h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        upload_rgba(cmd, f, vt->im.img, t->rgba.data(), t->w, t->h, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        t->backend = vt;
        return vt;
    }
    VkTex* vt = new VkTex;
    vt->w = t->w; vt->h = t->h; vt->version = t->version;
    vt->im = make_image(t->w, t->h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    upload_rgba(cmd, f, vt->im.img, t->rgba.data(), t->w, t->h, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    g_tex_cache[key] = {vt, g_frame_serial};
    g_tex_cache_bytes += vktex_bytes(vt);
    return vt;
}

// Render a textura: copia de la esquina (rt_w x rt_h, escalada) de un destino a una imagen muestreable.
// Una copia por (destino, tamaño); se rehace en cada pase que la usa (fuera del render pass).
struct RtCopy { VkTex* vt = nullptr; int scale = 0; };
std::unordered_map<uint64_t, RtCopy> g_rt_copies;

VkTex* rt_texture(VkCommandBuffer cmd, uint32_t fb, uint32_t w, uint32_t h) {
    auto it = g_targets.find(fb);
    if (it == g_targets.end()) return nullptr;
    Target* t = it->second;
    const int s = t->scale;
    uint64_t key = (uint64_t)fb << 32 | (uint64_t)w << 16 | h;
    RtCopy& rc = g_rt_copies[key];
    if (rc.vt && rc.scale != s) { VkTex* old = rc.vt; defer([old] { destroy_vktex(old); }); rc.vt = nullptr; }
    if (!rc.vt) {
        rc.vt = new VkTex; rc.scale = s;
        rc.vt->w = w * s; rc.vt->h = h * s;
        rc.vt->im = make_image(rc.vt->w, rc.vt->h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    }
    VkTex* vt = rc.vt;
    uint32_t cw = std::min(vt->w, t->w), ch = std::min(vt->h, t->h);
    barrier(cmd, t->color.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    barrier(cmd, vt->im.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageCopy c{};
    c.srcSubresource = c.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.extent = {cw, ch, 1};
    vkCmdCopyImage(cmd, t->color.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vt->im.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    barrier(cmd, vt->im.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    barrier(cmd, t->color.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    return vt;
}

// VRAM (lo que la CPU escribió) -> RGBA8 480x272.
void vram_to_rgba(uint32_t fb, uint32_t stride, uint32_t fmt) {
    g_vram_rgba.resize(kPspW * kPspH);
    for (uint32_t y = 0; y < kPspH; y++)
        for (uint32_t x = 0; x < kPspW; x++) {
            uint32_t c;
            if (fmt == 3) c = r32(fb + 4 * (y * stride + x));
            else {
                uint16_t v; memcpy(&v, ptr(fb + 2 * (y * stride + x)), 2);
                uint32_t r, g, b;
                if (fmt == 0) { r = (v & 31) << 3; g = ((v >> 5) & 63) << 2; b = ((v >> 11) & 31) << 3; }
                else if (fmt == 1) { r = (v & 31) << 3; g = ((v >> 5) & 31) << 3; b = ((v >> 10) & 31) << 3; }
                else { r = (v & 15) << 4; g = ((v >> 4) & 15) << 4; b = ((v >> 8) & 15) << 4; }
                c = r | g << 8 | b << 16;
            }
            g_vram_rgba[y * kPspW + x] = c | 0xFF000000u;
        }
}

void update_title() {
    char t[256];
    snprintf(t, sizeof t, "LittleBigPlanet  -  %dx (%ux%u)%s  [F1/F2 resolución, F3 filtro, F4 vsync, F5 60fps(%s), F11 pantalla completa, F12 captura con trazado, F10 secuencia]",
             g_video.render_scale, kPspW * g_video.render_scale, kPspH * g_video.render_scale, g_video.vsync ? "" : "  sin vsync", g_video.fps_unlock ? "ON" : "off");
    SDL_SetWindowTitle(g_win, t);
}

std::string g_pending_shot;
}
void backend_request_screenshot(const std::string& p) { g_pending_shot = p; }
namespace {

} // namespace

// ---------------- API ----------------
bool backend_active() { return g_active; }

static VKAPI_ATTR VkBool32 VKAPI_CALL dbg_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT,
                                             const VkDebugUtilsMessengerCallbackDataEXT* d, void*) {
    if (sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) LOGW("vk", "%s", d->pMessage);
    return VK_FALSE;
}

bool backend_init(const char* title) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) { vk_fail(std::string("SDL_Init: ") + SDL_GetError()); return false; }
#ifdef __ANDROID__
    g_video.fullscreen = true;   // en el teléfono siempre pantalla completa (modo inmersivo)
#endif
#ifdef __ANDROID__
    SDL_WindowFlags wf = SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY;   // sin RESIZABLE: SDL no habilita el modo vertical
#else
    SDL_WindowFlags wf = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#endif
    if (g_video.fullscreen) wf |= SDL_WINDOW_FULLSCREEN;
    int ws = std::clamp(g_video.render_scale, 2, 3);
    g_win = SDL_CreateWindow(title, kPspW * ws, kPspH * ws, wf);
    if (!g_win) { vk_fail(std::string("SDL_CreateWindow: ") + SDL_GetError()); return false; }
    PFN_vkGetInstanceProcAddr gipa = nullptr;
    g_driver_name.clear();
    if (!g_video.gpu_driver.empty()) {
        gpu_driver::Info d;
        if (gpu_driver::guard_tripped()) {
            LOGW("vk", "el driver propio %s hizo caer la app al arrancar: se vuelve al del sistema", g_video.gpu_driver.c_str());
            g_driver_note = "The custom driver crashed, so the system driver is in use";
        } else if (!gpu_driver::find(g_video.gpu_driver, d)) {
            LOGW("vk", "driver propio %s no encontrado: se usa el del sistema", g_video.gpu_driver.c_str());
            g_driver_note = "The custom driver is missing, so the system driver is in use";
        } else {
            gpu_driver::guard_begin();
            gipa = (PFN_vkGetInstanceProcAddr)gpu_driver::open(d);
            if (gipa) { g_driver_name = d.name; LOGI("vk", "driver propio: %s (%s)", d.name.c_str(), d.lib.c_str()); }
            else { gpu_driver::guard_end(); g_driver_note = "The custom driver could not be loaded, so the system driver is in use"; }
        }
        if (!gipa) { gpu_driver::guard_end(); g_video.gpu_driver.clear(); config_save(); }
    }
    if (!gipa) gipa = (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
    if (!gipa) { vk_fail(std::string("no Vulkan loader: ") + SDL_GetError()); return false; }
    volkInitializeCustom(gipa);

    Uint32 next = 0;
    const char* const* sexts = SDL_Vulkan_GetInstanceExtensions(&next);
    std::vector<const char*> exts(sexts, sexts + next);
    std::vector<const char*> layers;
    bool validation = getenv("LBP_VK_VALIDATION") != nullptr;
    if (validation) { layers.push_back("VK_LAYER_KHRONOS_validation"); exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME); }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "lbp_runtime"; app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = (uint32_t)exts.size(); ici.ppEnabledExtensionNames = exts.data();
    ici.enabledLayerCount = (uint32_t)layers.size(); ici.ppEnabledLayerNames = layers.data();
    if (vkCreateInstance(&ici, nullptr, &g_inst) != VK_SUCCESS) { vk_fail("vkCreateInstance failed"); return false; }
    volkLoadInstance(g_inst);
    if (validation) {
        VkDebugUtilsMessengerCreateInfoEXT di{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        di.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        di.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
        di.pfnUserCallback = dbg_cb;
        vkCreateDebugUtilsMessengerEXT(g_inst, &di, nullptr, &g_dbg);
    }
#ifdef __ANDROID__
    // La superficie se crea con el mismo cargador de Vulkan que la instancia (puede ser el de un driver propio,
    // distinto del que abrió SDL).
    {
        VkResult r = create_android_surface();
        if (r != VK_SUCCESS) { vk_fail("Vulkan surface failed (" + std::to_string((int)r) + ")"); return false; }
        SDL_AddEventWatch(app_events, nullptr);
    }
#else
    if (!SDL_Vulkan_CreateSurface(g_win, g_inst, nullptr, &g_surf)) { vk_fail(std::string("Vulkan surface: ") + SDL_GetError()); return false; }
#endif

    uint32_t n = 0; vkEnumeratePhysicalDevices(g_inst, &n, nullptr);
    std::vector<VkPhysicalDevice> devs(n); vkEnumeratePhysicalDevices(g_inst, &n, devs.data());
    int best = -1, best_score = -1;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t qn = 0; vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qs(qn); vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &qn, qs.data());
        for (uint32_t q = 0; q < qn; q++) {
            VkBool32 pres = VK_FALSE; vkGetPhysicalDeviceSurfaceSupportKHR(devs[i], q, g_surf, &pres);
            if (!(qs[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !pres) continue;
            VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(devs[i], &p);
            int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
            if (score > best_score) { best_score = score; best = (int)i; g_qfam = q; }
            break;
        }
    }
    if (best < 0) { vk_fail("no Vulkan GPU can present to the screen"); return false; }
    g_pdev = devs[best];
    vkGetPhysicalDeviceProperties(g_pdev, &g_props);
    vkGetPhysicalDeviceMemoryProperties(g_pdev, &g_memprops);
    VkPhysicalDeviceFeatures feats; vkGetPhysicalDeviceFeatures(g_pdev, &feats);
    LOGI("vk", "GPU: %s (Vulkan %u.%u.%u, fabricante 0x%X, driver 0x%X)", g_props.deviceName, VK_API_VERSION_MAJOR(g_props.apiVersion),
         VK_API_VERSION_MINOR(g_props.apiVersion), VK_API_VERSION_PATCH(g_props.apiVersion), g_props.vendorID, g_props.driverVersion);
    {
        VkFormatProperties fp; vkGetPhysicalDeviceFormatProperties(g_pdev, VK_FORMAT_R8G8B8A8_UNORM, &fp);
        LOGI("vk", "RGBA8: funciones 0x%X (copia origen %d, destino %d, color %d, filtro lineal %d)", fp.optimalTilingFeatures,
             !!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT), !!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT),
             !!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT),
             !!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT));
    }
    for (VkFormat f : {VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D32_SFLOAT}) {
        VkFormatProperties fp; vkGetPhysicalDeviceFormatProperties(g_pdev, f, &fp);
        if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) { g_depth_fmt = f; break; }
    }
    LOGI("vk", "profundidad: formato %d, depthClamp %d", (int)g_depth_fmt, (int)feats.depthClamp);
    if (g_depth_fmt == VK_FORMAT_UNDEFINED) { vk_fail("no depth buffer format"); return false; }

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = g_qfam; qci.queueCount = 1; qci.pQueuePriorities = &prio;
    VkPhysicalDeviceFeatures en{};
    g_depth_clamp = feats.depthClamp && !getenv("LBP_NO_DEPTH_CLAMP"); en.depthClamp = g_depth_clamp;
    const char* dexts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1; dci.ppEnabledExtensionNames = dexts; dci.pEnabledFeatures = &en;
    if (vkCreateDevice(g_pdev, &dci, nullptr, &g_dev) != VK_SUCCESS) { vk_fail("vkCreateDevice failed"); return false; }
    volkLoadDevice(g_dev);
    vkGetDeviceQueue(g_dev, g_qfam, 0, &g_queue);

    // Render pass único: color RGBA8 + profundidad, ambos se conservan entre pases.
    VkAttachmentDescription at[2]{};
    at[0].format = VK_FORMAT_R8G8B8A8_UNORM; at[0].samples = VK_SAMPLE_COUNT_1_BIT;
    at[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; at[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    at[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at[0].initialLayout = at[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    at[1].format = g_depth_fmt; at[1].samples = VK_SAMPLE_COUNT_1_BIT;
    at[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; at[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    at[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD; at[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
    at[1].initialLayout = at[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    VkAttachmentReference cref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}, dref{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount = 1; sp.pColorAttachments = &cref; sp.pDepthStencilAttachment = &dref;
    VkSubpassDependency dep[2]{};
    dep[0].srcSubpass = VK_SUBPASS_EXTERNAL; dep[0].dstSubpass = 0;
    dep[1].srcSubpass = 0; dep[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    for (auto& d : dep) {
        d.srcStageMask = d.dstStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        d.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; d.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    }
    VkRenderPassCreateInfo rpi{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpi.attachmentCount = 2; rpi.pAttachments = at; rpi.subpassCount = 1; rpi.pSubpasses = &sp; rpi.dependencyCount = 2; rpi.pDependencies = dep;
    VKCHECK(vkCreateRenderPass(g_dev, &rpi, nullptr, &g_rpass));

    VkDescriptorSetLayoutBinding b{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dli.bindingCount = 1; dli.pBindings = &b;
    VKCHECK(vkCreateDescriptorSetLayout(g_dev, &dli, nullptr, &g_dsl));
    VkPushConstantRange pcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConsts)};
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1; pli.pSetLayouts = &g_dsl; pli.pushConstantRangeCount = 1; pli.pPushConstantRanges = &pcr;
    VKCHECK(vkCreatePipelineLayout(g_dev, &pli, nullptr, &g_playout));
    VkShaderModuleCreateInfo smi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    smi.codeSize = sizeof kVS; smi.pCode = kVS; VKCHECK(vkCreateShaderModule(g_dev, &smi, nullptr, &g_vs));
    smi.codeSize = sizeof kFS; smi.pCode = kFS; VKCHECK(vkCreateShaderModule(g_dev, &smi, nullptr, &g_fs));
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 65536};
    VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT; dpi.maxSets = 65536; dpi.poolSizeCount = 1; dpi.pPoolSizes = &ps;
    VKCHECK(vkCreateDescriptorPool(g_dev, &dpi, nullptr, &g_dpool));
    for (int i = 0; i < 8; i++) {
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter = si.minFilter = (i & 1) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.addressModeU = (i & 2) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeV = (i & 4) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        VKCHECK(vkCreateSampler(g_dev, &si, nullptr, &g_samplers[i]));
    }
    VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cpi.queueFamilyIndex = g_qfam; cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VKCHECK(vkCreateCommandPool(g_dev, &cpi, nullptr, &g_oneshot_pool));
    for (auto& f : g_frames) {
        VkCommandPoolCreateInfo fpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        fpi.queueFamilyIndex = g_qfam;
        VKCHECK(vkCreateCommandPool(g_dev, &fpi, nullptr, &f.pool));
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = f.pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
        VKCHECK(vkAllocateCommandBuffers(g_dev, &ai, &f.cmd));
        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VKCHECK(vkCreateFence(g_dev, &fci, nullptr, &f.fence));
        VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VKCHECK(vkCreateSemaphore(g_dev, &sci, nullptr, &f.acquired));
    }
    // Textura blanca para dibujos sin textura, e imagen para el framebuffer escrito por la CPU.
    g_white.w = g_white.h = 1;
    g_white.im = make_image(1, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    g_vram = make_image(kPspW, kPspH, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    Buf tmp = make_buf(4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    uint32_t white = 0xFFFFFFFFu; memcpy(tmp.map, &white, 4);
    one_shot([&](VkCommandBuffer cmd) {
        barrier(cmd, g_white.im.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy c{}; c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; c.imageExtent = {1, 1, 1};
        vkCmdCopyBufferToImage(cmd, tmp.b, g_white.im.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        barrier(cmd, g_white.im.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        barrier(cmd, g_vram.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    });
    destroy_buf(tmp);
    create_swapchain();
    g_active = true;
    update_title();
    LOGI("vk", "backend listo: resolución interna %dx, profundidad fmt %d, depthClamp %d", g_video.render_scale, (int)g_depth_fmt, (int)g_depth_clamp);
    return true;
}

void backend_submit(Pass& p) {
    if (!g_active || p.draws.empty()) return;
    Frame& f = begin_frame();
    VkCommandBuffer cmd = f.cmd;
    Target* t = get_target(cmd, p.fb, p.stride);
    t->last_draw = g_present_count;
    const int s = t->scale;
    // Subidas de textura: fuera del render pass.
    std::vector<VkTex*> vts(p.draws.size(), &g_white);
    std::unordered_map<uint64_t, VkTex*> rt_done;   // una copia por destino en este pase
    for (size_t i = 0; i < p.draws.size(); i++) {
        const Draw& d = p.draws[i];
        if (!d.tex) continue;
        VkTex* rv = nullptr;
        if (d.rt_fb) {
            uint64_t k = (uint64_t)d.rt_fb << 32 | (uint64_t)d.rt_w << 16 | d.rt_h;
            auto it = rt_done.find(k);
            rv = it != rt_done.end() ? it->second : (rt_done[k] = rt_texture(cmd, d.rt_fb, d.rt_w, d.rt_h));
        }
        vts[i] = rv ? rv : ensure_texture(cmd, f, d.tex);
    }
    VkDeviceSize vbytes = p.verts.size() * sizeof(Vtx);
    VkDeviceSize voff = alloc_in(f.vb, vbytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    memcpy(f.vb.map + voff, p.verts.data(), vbytes);

    VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rb.renderPass = g_rpass; rb.framebuffer = t->fbo; rb.renderArea = {{0, 0}, {t->w, t->h}};
    vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp{0, 0, (float)t->w, (float)t->h, 0.0f, 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdBindVertexBuffers(cmd, 0, 1, &f.vb.b, &voff);
    VkPipeline cur = VK_NULL_HANDLE;
    for (size_t i = 0; i < p.draws.size(); i++) {
        const Draw& d = p.draws[i];
        int x0 = std::clamp(d.scissor[0] * s, 0, (int)t->w), y0 = std::clamp(d.scissor[1] * s, 0, (int)t->h);
        int x1 = std::clamp(d.scissor[2] * s, 0, (int)t->w), y1 = std::clamp(d.scissor[3] * s, 0, (int)t->h);
        if (x1 <= x0 || y1 <= y0 || !d.count) continue;
        VkPipeline pl = get_pipe(d.pipe);
        if (pl != cur) { vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pl); cur = pl; }
        VkRect2D sc{{x0, y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdSetBlendConstants(cmd, d.pc.blend_fix_b);
        vkCmdSetStencilReference(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, d.st_ref);
        vkCmdSetStencilCompareMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, d.st_cmask);
        vkCmdSetStencilWriteMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, d.st_wmask);
        int samp = (d.tex_linear ? 1 : 0) | (d.tex_clamp_u ? 2 : 0) | (d.tex_clamp_v ? 4 : 0);
        VkDescriptorSet set = get_set(vts[i], samp);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_playout, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cmd, g_playout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConsts), &d.pc);
        vkCmdDraw(cmd, d.count, 1, d.first, 0);
    }
    vkCmdEndRenderPass(cmd);
}

void backend_present(uint32_t fb, uint32_t stride, uint32_t fmt) {
    if (!g_active) return;
#ifdef __ANDROID__
    if (g_background) { SDL_Delay(16); return; }
    if (g_new_surface) {
        if (!recreate_surface()) { SDL_Delay(16); return; }
        g_new_surface = false;
    }
#endif
    Frame& f = begin_frame();
    VkCommandBuffer cmd = f.cmd;
    // Fuente: el destino renderizado por la GPU si se dibujó hace poco; si no, la VRAM (CPU).
    auto it = g_targets.find(fb);
    Target* t = (it != g_targets.end() && it->second->last_draw + 2 >= g_present_count) ? it->second : nullptr;
    VkImage src; uint32_t sw, sh; VkImageLayout src_layout;
    if (t) {
        src = t->color.img; sw = kPspW * t->scale; sh = kPspH * t->scale; src_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barrier(cmd, src, VK_IMAGE_ASPECT_COLOR_BIT, src_layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    } else {
        vram_to_rgba(fb, stride ? stride : 512, fmt);
        upload_rgba(cmd, f, g_vram.img, g_vram_rgba.data(), kPspW, kPspH, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        src = g_vram.img; sw = kPspW; sh = kPspH; src_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    }
    g_last_src = src; g_last_layout = src_layout; g_last_w = sw; g_last_h = sh;

    if (g_swap_dirty) create_swapchain();
    bool acquired = false; uint32_t idx = 0;
    if (g_swap && g_swap_ext.width && g_swap_ext.height) {
        VkResult r = vkAcquireNextImageKHR(g_dev, g_swap, UINT64_MAX, f.acquired, VK_NULL_HANDLE, &idx);
        if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) { acquired = true; if (r == VK_SUBOPTIMAL_KHR) g_swap_dirty = !kIgnoreSuboptimal; }
        else g_swap_dirty = true;
    }
    if (acquired) {
        VkImage dst = g_swap_imgs[idx];
        barrier(cmd, dst, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkClearColorValue black{}; VkImageSubresourceRange rr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &rr);
        int W = (int)g_swap_ext.width, H = (int)g_swap_ext.height, dx = 0, dy = 0, dw = W, dh = H;
        if (g_video.keep_aspect) {
            if ((int64_t)W * kPspH > (int64_t)H * kPspW) { dw = (int)((int64_t)H * kPspW / kPspH); dx = (W - dw) / 2; }
            else { dh = (int)((int64_t)W * kPspH / kPspW); dy = (H - dh) / 2; }
        }
        VkImageBlit bl{};
        bl.srcSubresource = bl.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        bl.srcOffsets[1] = {(int)sw, (int)sh, 1};
        bl.dstOffsets[0] = {dx, dy, 0}; bl.dstOffsets[1] = {dx + dw, dy + dh, 1};
        const VkFilter filt = g_video.linear_present ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        // Dibujo sobre la pantalla (controles táctiles): se compone en un destino del tamaño de la
        // pantalla (imagen del juego + dibujo) y eso se copia al swapchain.
        Pass ov;
        if (g_screen_overlay) { ov.fb = kScreenFb; ov.stride = (uint32_t)W; g_screen_overlay(ov, (uint32_t)W, (uint32_t)H); }
        if (!ov.draws.empty()) {
            g_screen_h = (uint32_t)H;
            Target* st = get_target(cmd, kScreenFb, (uint32_t)W);
            barrier(cmd, st->color.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            vkCmdClearColorImage(cmd, st->color.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &rr);
            vkCmdBlitImage(cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, st->color.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, filt);
            barrier(cmd, st->color.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            backend_submit(ov);
            barrier(cmd, st->color.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkImageBlit full{};
            full.srcSubresource = full.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            full.srcOffsets[1] = full.dstOffsets[1] = {W, H, 1};
            vkCmdBlitImage(cmd, st->color.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &full, VK_FILTER_NEAREST);
            barrier(cmd, st->color.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        } else {
            vkCmdBlitImage(cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, filt);
        }
        barrier(cmd, dst, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    if (t) barrier(cmd, src, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, src_layout);
    vkEndCommandBuffer(cmd);
    VkPipelineStageFlags ws = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
    if (acquired) {
        si.waitSemaphoreCount = 1; si.pWaitSemaphores = &f.acquired; si.pWaitDstStageMask = &ws;
        si.signalSemaphoreCount = 1; si.pSignalSemaphores = &g_render_done[idx];
    }
    VKCHECK(vkQueueSubmit(g_queue, 1, &si, f.fence));
    if (acquired) {
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1; pi.pWaitSemaphores = &g_render_done[idx];
        pi.swapchainCount = 1; pi.pSwapchains = &g_swap; pi.pImageIndices = &idx;
        VkResult r = vkQueuePresentKHR(g_queue, &pi);
        if (r == VK_ERROR_OUT_OF_DATE_KHR || (r == VK_SUBOPTIMAL_KHR && !kIgnoreSuboptimal)) g_swap_dirty = true;
    }
    f.recording = false;
    g_fi = (g_fi + 1) % kFrames;
    g_present_count++;
    if (!g_pending_shot.empty()) { std::string pth; pth.swap(g_pending_shot); backend_screenshot(pth); }
    if (!g_vk_error.empty()) report_vk_error();
    static bool first = true;   // el driver propio llegó a mostrar un cuadro: ya no se lo considera peligroso
    if (first) { first = false; if (!g_driver_name.empty()) gpu_driver::guard_end(); }
    backend_pump_events();
}

bool backend_screenshot(const std::string& path) {
    if (!g_active || !g_last_src || g_frames[g_fi].recording) return false;
    VkDeviceSize n = (VkDeviceSize)g_last_w * g_last_h * 4;
    Buf rb = make_buf(n, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    vkDeviceWaitIdle(g_dev);
    one_shot([&](VkCommandBuffer cmd) {
        if (g_last_layout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL)
            barrier(cmd, g_last_src, VK_IMAGE_ASPECT_COLOR_BIT, g_last_layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy c{}; c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; c.imageExtent = {g_last_w, g_last_h, 1};
        vkCmdCopyImageToBuffer(cmd, g_last_src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb.b, 1, &c);
        if (g_last_layout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL)
            barrier(cmd, g_last_src, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_last_layout);
    });
    bool ok = write_png(path, (const uint32_t*)rb.map, g_last_w, g_last_h, g_last_w);
    destroy_buf(rb);
    if (ok) LOGI("vk", "captura %s (%ux%u)", path.c_str(), g_last_w, g_last_h);
    return ok;
}

void backend_apply_options() {
    if (!g_active) return;
    g_video.render_scale = std::clamp(g_video.render_scale, 1, kMaxRenderScale);
    // Límite del dispositivo: el destino más ancho es de 512 píxeles de la PSP.
    while (g_video.render_scale > 1 && 512u * g_video.render_scale > g_props.limits.maxImageDimension2D) g_video.render_scale--;
    SDL_SetWindowFullscreen(g_win, g_video.fullscreen);
    g_swap_dirty = true;
    // Los destinos con otra escala se recrean al próximo dibujo (get_target compara la escala).
    update_title();
    config_save();
}

// Controles: input.cpp (teclado + mandos). Se suman a lo que hubiera antes (p. ej. LBP_AUTOPRESS).
static uint32_t (*g_prev_input)() = nullptr;
static uint32_t backend_input_buttons() { return input::buttons() | (g_prev_input ? g_prev_input() : 0); }
void backend_hook_input() {
    input::init();
    g_prev_input = g_input_buttons;
    g_input_buttons = backend_input_buttons;
    g_input_analog = input::analog;
}

void backend_pump_events() {
    if (!g_active) return;
    input::update();
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type != SDL_EVENT_QUIT && g_event_hook && g_event_hook(e)) continue;
        input::handle_event(e);
        switch (e.type) {
            case SDL_EVENT_QUIT:
                LOGI("vk", "ventana cerrada");
                std::exit(0);
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_RESIZED:
                g_swap_dirty = true; break;
            case SDL_EVENT_KEY_DOWN:
                if (e.key.repeat) break;
                switch (e.key.scancode) {
                    case SDL_SCANCODE_F1: g_video.render_scale--; backend_apply_options(); break;
                    case SDL_SCANCODE_F2: g_video.render_scale++; backend_apply_options(); break;
                    case SDL_SCANCODE_F3: g_video.linear_present = !g_video.linear_present; backend_apply_options(); break;
                    case SDL_SCANCODE_F4: g_video.vsync = !g_video.vsync; backend_apply_options(); break;
                    case SDL_SCANCODE_5: case SDL_SCANCODE_F5: g_video.fps_unlock = !g_video.fps_unlock; update_title(); config_save(); LOGI("vk", "fps: %s", g_video.fps_unlock ? "60 (sin tope)" : "30 (original)"); break;
                    case SDL_SCANCODE_F11: g_video.fullscreen = !g_video.fullscreen; backend_apply_options(); break;
                    case SDL_SCANCODE_7: case SDL_SCANCODE_F7: rt::census_start(); break;   // censo de funciones (3 s)
                    case SDL_SCANCODE_8: case SDL_SCANCODE_F8: rt::joints_dump(); break;    // uniones del mundo físico
                    case SDL_SCANCODE_9: rt::joint_gain_cycle(); break;   // ganancia de los resortes a 60 (prueba)
                    // F9 y F12: captura + trazado del cuadro (ge_trace_NNN.png/.txt y sus texturas)
                    case SDL_SCANCODE_F9: case SDL_SCANCODE_F12:
                        trace_next_frame(); LOGI("ge", "captura con trazado del próximo cuadro"); break;
                    case SDL_SCANCODE_F10:   // secuencia de ~1,5 s para animaciones y efectos
                        trace_next_frame(45); LOGI("ge", "trazando los próximos 45 cuadros"); break;
                    default: break;
                }
                break;
            default: break;
        }
    }
}

const std::string& backend_error() { return g_vk_error; }
bool backend_depth_clamp() { return g_depth_clamp; }
const std::string& backend_driver_name() { return g_driver_name; }
const std::string& backend_driver_note() { return g_driver_note; }

// Si Vulkan falló, se avisa una vez con el error y dónde está el registro (si no, solo se vería negro).
void report_vk_error() {
    static bool shown = false;
    if (shown || g_vk_error.empty()) return;
    shown = true;
#ifdef __ANDROID__
    const std::string msg = "Your GPU driver reported a graphics error, so the game may show a black screen:\n\n" + g_vk_error +
        "\n\nGPU: " + std::string(g_props.deviceName) +
        "\n\nPlease report it and attach Download/LittleBigRecomp-log.txt:\nhttps://github.com/notsagxyz/LittleBigRecomp/issues";
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "LittleBigRecomp", msg.c_str(), nullptr);
#endif
}

void backend_shutdown() {
    if (!g_active) return;
    vkDeviceWaitIdle(g_dev);
    g_active = false;
}

} // namespace rt::ge
