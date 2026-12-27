#include "../gfx_internal.h"
#include "../gfx_backend.h"

#if defined(_WIN32)
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#endif
#include <vulkan/vulkan.h>

#include <stdlib.h>
#include <string.h>

typedef struct {
    VkInstance instance;
    VkSurfaceKHR surface;
    VkPhysicalDevice physical;
    VkDevice device;
    VkQueue graphics_queue;
    VkQueue present_queue;
    uint32_t graphics_family;
    uint32_t present_family;
    VkSwapchainKHR swapchain;
    VkFormat swapchain_format;
    VkExtent2D swapchain_extent;
    uint32_t image_count;
    VkImage* images;
    VkImageView* image_views;
    VkRenderPass render_pass;
    VkFramebuffer* framebuffers;
    VkCommandPool command_pool;
    VkCommandBuffer* command_buffers;
    VkSemaphore* image_available;
    VkSemaphore* render_finished;
    VkFence* in_flight;
    uint32_t current_frame;
    uint32_t current_image_index;
    int has_begun;
    float clear_r, clear_g, clear_b, clear_a;
    int width, height;
    HWND hwnd;
} VkState;

static void vk_check(VkResult r, const char* msg) {
    if (r != VK_SUCCESS) set_error(msg);
}

static int create_instance(VkState* s) {
    VkApplicationInfo app_info = {0};
    app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app_info.pApplicationName = "Vyx";
    app_info.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    app_info.pEngineName = "Vyx";
    app_info.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    app_info.apiVersion = VK_API_VERSION_1_0;

    const char* extensions[] = {
#if defined(_WIN32)
        VK_KHR_WIN32_SURFACE_EXTENSION_NAME,
#endif
        VK_KHR_SURFACE_EXTENSION_NAME,
    };

    VkInstanceCreateInfo ci = {0};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app_info;
    ci.enabledExtensionCount = 2;
    ci.ppEnabledExtensionNames = extensions;

    VkResult r = vkCreateInstance(&ci, NULL, &s->instance);
    if (r != VK_SUCCESS) { set_error("cannot create vulkan instance"); return 0; }
    return 1;
}

static int create_surface(VkState* s) {
#if defined(_WIN32)
    VkWin32SurfaceCreateInfoKHR ci = {0};
    ci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    ci.hinstance = GetModuleHandle(NULL);
    ci.hwnd = s->hwnd;
    VkResult r = vkCreateWin32SurfaceKHR(s->instance, &ci, NULL, &s->surface);
    if (r != VK_SUCCESS) { set_error("cannot create vulkan surface"); return 0; }
    return 1;
#else
    set_error("vulkan surface not supported on this platform");
    return 0;
#endif
}

static int pick_physical_device(VkState* s) {
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(s->instance, &count, NULL);
    if (count == 0) { set_error("no vulkan physical device"); return 0; }
    VkPhysicalDevice* devices = (VkPhysicalDevice*)malloc(count * sizeof(VkPhysicalDevice));
    vkEnumeratePhysicalDevices(s->instance, &count, devices);
    s->physical = devices[0];
    free(devices);

    uint32_t qcount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(s->physical, &qcount, NULL);
    VkQueueFamilyProperties* qprops = (VkQueueFamilyProperties*)malloc(qcount * sizeof(VkQueueFamilyProperties));
    vkGetPhysicalDeviceQueueFamilyProperties(s->physical, &qcount, qprops);

    int found_graphics = 0, found_present = 0;
    for (uint32_t i = 0; i < qcount; i++) {
        if ((qprops[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && !found_graphics) {
            s->graphics_family = i; found_graphics = 1;
        }
        VkBool32 present_support = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(s->physical, i, s->surface, &present_support);
        if (present_support && !found_present) {
            s->present_family = i; found_present = 1;
        }
    }
    free(qprops);
    if (!found_graphics || !found_present) { set_error("no suitable queue family"); return 0; }
    return 1;
}

static int create_device(VkState* s) {
    float priority = 1.0f;
    VkDeviceQueueCreateInfo qcis[2] = {0};
    uint32_t unique_families[2] = {s->graphics_family, s->present_family};
    int nq = 1;
    if (s->graphics_family != s->present_family) nq = 2;

    for (int i = 0; i < nq; i++) {
        qcis[i].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        qcis[i].queueFamilyIndex = unique_families[i];
        qcis[i].queueCount = 1;
        qcis[i].pQueuePriorities = &priority;
    }

    const char* device_extensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };

    VkDeviceCreateInfo ci = {0};
    ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    ci.queueCreateInfoCount = nq;
    ci.pQueueCreateInfos = qcis;
    ci.enabledExtensionCount = 1;
    ci.ppEnabledExtensionNames = device_extensions;

    VkResult r = vkCreateDevice(s->physical, &ci, NULL, &s->device);
    if (r != VK_SUCCESS) { set_error("cannot create vulkan device"); return 0; }
    vkGetDeviceQueue(s->device, s->graphics_family, 0, &s->graphics_queue);
    vkGetDeviceQueue(s->device, s->present_family, 0, &s->present_queue);
    return 1;
}

static int create_swapchain(VkState* s) {
    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s->physical, s->surface, &caps);

    uint32_t format_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(s->physical, s->surface, &format_count, NULL);
    VkSurfaceFormatKHR* formats = (VkSurfaceFormatKHR*)malloc(format_count * sizeof(VkSurfaceFormatKHR));
    vkGetPhysicalDeviceSurfaceFormatsKHR(s->physical, s->surface, &format_count, formats);

    VkSurfaceFormatKHR chosen = formats[0];
    for (uint32_t i = 0; i < format_count; i++) {
        if (formats[i].format == VK_FORMAT_B8G8R8A8_SRGB && formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = formats[i]; break;
        }
    }
    free(formats);

    VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR;

    VkExtent2D extent;
    if (caps.currentExtent.width != UINT32_MAX) {
        extent = caps.currentExtent;
    } else {
        extent.width = (uint32_t)s->width;
        extent.height = (uint32_t)s->height;
        if (extent.width < caps.minImageExtent.width) extent.width = caps.minImageExtent.width;
        if (extent.width > caps.maxImageExtent.width) extent.width = caps.maxImageExtent.width;
        if (extent.height < caps.minImageExtent.height) extent.height = caps.minImageExtent.height;
        if (extent.height > caps.maxImageExtent.height) extent.height = caps.maxImageExtent.height;
    }

    uint32_t image_count = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && image_count > caps.maxImageCount) image_count = caps.maxImageCount;

    VkSwapchainCreateInfoKHR ci = {0};
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = s->surface;
    ci.minImageCount = image_count;
    ci.imageFormat = chosen.format;
    ci.imageColorSpace = chosen.colorSpace;
    ci.imageExtent = extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = (s->graphics_family != s->present_family) ? VK_SHARING_MODE_CONCURRENT : VK_SHARING_MODE_EXCLUSIVE;
    uint32_t families[2] = {s->graphics_family, s->present_family};
    ci.queueFamilyIndexCount = (s->graphics_family != s->present_family) ? 2 : 0;
    ci.pQueueFamilyIndices = (s->graphics_family != s->present_family) ? families : NULL;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = present_mode;
    ci.clipped = VK_TRUE;

    VkResult r = vkCreateSwapchainKHR(s->device, &ci, NULL, &s->swapchain);
    if (r != VK_SUCCESS) { set_error("cannot create swapchain"); return 0; }

    s->swapchain_format = chosen.format;
    s->swapchain_extent = extent;

    vkGetSwapchainImagesKHR(s->device, s->swapchain, &s->image_count, NULL);
    s->images = (VkImage*)malloc(s->image_count * sizeof(VkImage));
    vkGetSwapchainImagesKHR(s->device, s->swapchain, &s->image_count, s->images);

    s->image_views = (VkImageView*)malloc(s->image_count * sizeof(VkImageView));
    for (uint32_t i = 0; i < s->image_count; i++) {
        VkImageViewCreateInfo ivci = {0};
        ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivci.image = s->images[i];
        ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivci.format = s->swapchain_format;
        ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ivci.subresourceRange.baseMipLevel = 0;
        ivci.subresourceRange.levelCount = 1;
        ivci.subresourceRange.baseArrayLayer = 0;
        ivci.subresourceRange.layerCount = 1;
        vkCreateImageView(s->device, &ivci, NULL, &s->image_views[i]);
    }
    return 1;
}

static int create_render_pass(VkState* s) {
    VkAttachmentDescription color_attach = {0};
    color_attach.format = s->swapchain_format;
    color_attach.samples = VK_SAMPLE_COUNT_1_BIT;
    color_attach.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color_attach.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color_attach.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color_attach.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color_attach.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color_attach.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference color_ref = {0};
    color_ref.attachment = 0;
    color_ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass = {0};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color_ref;

    VkRenderPassCreateInfo ci = {0};
    ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    ci.attachmentCount = 1;
    ci.pAttachments = &color_attach;
    ci.subpassCount = 1;
    ci.pSubpasses = &subpass;

    VkResult r = vkCreateRenderPass(s->device, &ci, NULL, &s->render_pass);
    if (r != VK_SUCCESS) { set_error("cannot create render pass"); return 0; }
    return 1;
}

static int create_framebuffers(VkState* s) {
    s->framebuffers = (VkFramebuffer*)malloc(s->image_count * sizeof(VkFramebuffer));
    for (uint32_t i = 0; i < s->image_count; i++) {
        VkFramebufferCreateInfo ci = {0};
        ci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        ci.renderPass = s->render_pass;
        ci.attachmentCount = 1;
        ci.pAttachments = &s->image_views[i];
        ci.width = s->swapchain_extent.width;
        ci.height = s->swapchain_extent.height;
        ci.layers = 1;
        vkCreateFramebuffer(s->device, &ci, NULL, &s->framebuffers[i]);
    }
    return 1;
}

static int create_command_resources(VkState* s) {
    VkCommandPoolCreateInfo pool_ci = {0};
    pool_ci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_ci.queueFamilyIndex = s->graphics_family;
    pool_ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    vkCreateCommandPool(s->device, &pool_ci, NULL, &s->command_pool);

    s->command_buffers = (VkCommandBuffer*)malloc(s->image_count * sizeof(VkCommandBuffer));
    VkCommandBufferAllocateInfo alloc = {0};
    alloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc.commandPool = s->command_pool;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = s->image_count;
    vkAllocateCommandBuffers(s->device, &alloc, s->command_buffers);

    s->image_available = (VkSemaphore*)malloc(2 * sizeof(VkSemaphore));
    s->render_finished = (VkSemaphore*)malloc(2 * sizeof(VkSemaphore));
    s->in_flight = (VkFence*)malloc(2 * sizeof(VkFence));
    for (int i = 0; i < 2; i++) {
        VkSemaphoreCreateInfo sci = {0};
        sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        vkCreateSemaphore(s->device, &sci, NULL, &s->image_available[i]);
        vkCreateSemaphore(s->device, &sci, NULL, &s->render_finished[i]);
        VkFenceCreateInfo fci = {0};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        vkCreateFence(s->device, &fci, NULL, &s->in_flight[i]);
    }
    s->current_frame = 0;
    return 1;
}

int create_vulkan_app(int width, int height, const char* title) {
    (void)title;
    VkState* s = (VkState*)calloc(1, sizeof(VkState));
    if (!s) { set_error("out of memory"); return 0; }
    s->width = width;
    s->height = height;
    s->clear_r = 0.1f; s->clear_g = 0.1f; s->clear_b = 0.15f; s->clear_a = 1.0f;

#if defined(_WIN32)
    s->hwnd = CreateWindowExA(0, "STATIC", title ? title : "Vyx", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, width, height, NULL, NULL, GetModuleHandle(NULL), NULL);
    if (!s->hwnd) { free(s); set_error("cannot create window"); return 0; }
    ShowWindow(s->hwnd, SW_SHOW);
#endif

    if (!create_instance(s)) { free(s); return 0; }
    if (!create_surface(s)) { free(s); return 0; }
    if (!pick_physical_device(s)) { free(s); return 0; }
    if (!create_device(s)) { free(s); return 0; }
    if (!create_swapchain(s)) { free(s); return 0; }
    if (!create_render_pass(s)) { free(s); return 0; }
    if (!create_framebuffers(s)) { free(s); return 0; }
    if (!create_command_resources(s)) { free(s); return 0; }

    GfxApp* app = (GfxApp*)calloc(1, sizeof(GfxApp));
    if (!app) { free(s); set_error("out of memory"); return 0; }
    app->backend = kBackendVulkan;
    app->ops = gfx_vulkan_backend();
    app->width = width;
    app->height = height;
    app->open = 1;
    app->vk_state = s;
    s->current_frame = 0;

    init_app_state(app);
    int handle = push_app(app);
    if (handle == 0) { free(s); free(app); set_error("out of memory"); return 0; }
    return handle;
}

static void release_vulkan(GfxApp* app) {
    if (!app || !app->vk_state) return;
    VkState* s = (VkState*)app->vk_state;
    if (s->device) {
        vkDeviceWaitIdle(s->device);
        for (int i = 0; i < 2; i++) {
            if (s->image_available[i]) vkDestroySemaphore(s->device, s->image_available[i], NULL);
            if (s->render_finished[i]) vkDestroySemaphore(s->device, s->render_finished[i], NULL);
            if (s->in_flight[i]) vkDestroyFence(s->device, s->in_flight[i], NULL);
        }
        if (s->command_pool) vkDestroyCommandPool(s->device, s->command_pool, NULL);
        for (uint32_t i = 0; i < s->image_count; i++) {
            if (s->framebuffers) vkDestroyFramebuffer(s->device, s->framebuffers[i], NULL);
            if (s->image_views) vkDestroyImageView(s->device, s->image_views[i], NULL);
        }
        if (s->render_pass) vkDestroyRenderPass(s->device, s->render_pass, NULL);
        if (s->swapchain) vkDestroySwapchainKHR(s->device, s->swapchain, NULL);
        vkDestroyDevice(s->device, NULL);
    }
    if (s->surface) vkDestroySurfaceKHR(s->instance, s->surface, NULL);
    if (s->instance) vkDestroyInstance(s->instance, NULL);
    free(s->images); free(s->image_views); free(s->framebuffers); free(s->command_buffers);
    free(s->image_available); free(s->render_finished); free(s->in_flight);
    free(s);
    app->vk_state = NULL;
}

void vulkan_begin_frame(GfxApp* app) {
    if (!app || !app->vk_state) return;
    VkState* s = (VkState*)app->vk_state;
    VkFence fence = s->in_flight[s->current_frame];
    vkWaitForFences(s->device, 1, &fence, VK_TRUE, UINT64_MAX);

    uint32_t image_index = 0;
    VkResult ar = vkAcquireNextImageKHR(s->device, s->swapchain, UINT64_MAX, s->image_available[s->current_frame], VK_NULL_HANDLE, &image_index);
    if (ar != VK_SUCCESS && ar != VK_SUBOPTIMAL_KHR) { s->has_begun = 0; return; }
    s->current_image_index = image_index;

    vkResetFences(s->device, 1, &fence);

    VkCommandBuffer cmd = s->command_buffers[image_index];
    vkResetCommandBuffer(cmd, 0);

    VkCommandBufferBeginInfo bi = {0};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);

    VkClearValue clear_value = {{{s->clear_r, s->clear_g, s->clear_b, s->clear_a}}};

    VkRenderPassBeginInfo rpbi = {0};
    rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpbi.renderPass = s->render_pass;
    rpbi.framebuffer = s->framebuffers[image_index];
    rpbi.renderArea.offset.x = 0;
    rpbi.renderArea.offset.y = 0;
    rpbi.renderArea.extent = s->swapchain_extent;
    rpbi.clearValueCount = 1;
    rpbi.pClearValues = &clear_value;
    vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

    s->has_begun = 1;
}

void vulkan_clear(GfxApp* app, double red, double green, double blue, double alpha) {
    if (!app || !app->vk_state) return;
    VkState* s = (VkState*)app->vk_state;
    s->clear_r = (float)red; s->clear_g = (float)green; s->clear_b = (float)blue; s->clear_a = (float)alpha;
}

void vulkan_end_frame(GfxApp* app) {
    if (!app || !app->vk_state) return;
    VkState* s = (VkState*)app->vk_state;
    if (!s->has_begun) return;
    s->has_begun = 0;

    uint32_t image_index = s->current_image_index;
    VkCommandBuffer cmd = s->command_buffers[image_index];
    vkCmdEndRenderPass(cmd);
    vkEndCommandBuffer(cmd);

    VkSubmitInfo si = {0};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    VkSemaphore wait_sem = s->image_available[s->current_frame];
    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &wait_sem;
    si.pWaitDstStageMask = &wait_stage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    VkSemaphore signal_sem = s->render_finished[s->current_frame];
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &signal_sem;

    VkFence fence = s->in_flight[s->current_frame];
    vkQueueSubmit(s->graphics_queue, 1, &si, fence);

    VkPresentInfoKHR pi = {0};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &signal_sem;
    pi.swapchainCount = 1;
    pi.pSwapchains = &s->swapchain;
    pi.pImageIndices = &image_index;
    vkQueuePresentKHR(s->present_queue, &pi);

    s->current_frame = (s->current_frame + 1) % 2;
}

const GfxBackend gfx_vulkan_backend_ops = {
    "vulkan",
    create_vulkan_app,
    release_vulkan,
    vulkan_begin_frame,
    vulkan_clear,
    vulkan_end_frame,
};

const GfxBackend* gfx_vulkan_backend(void) { return &gfx_vulkan_backend_ops; }