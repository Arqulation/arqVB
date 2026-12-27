/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "screen.h"

#include "gfx-gl.h"
#include "gfx-vulkan.h"
#include "gpu/gpu.h"

#include <stdio.h>
#include <sys/stat.h>

static retro_environment_t environ_cb;
static retro_log_printf_t log_cb;
static struct retro_hw_render_callback hw;
static GfxDevice* device;
static struct Gpu* gpu;
static char cache[4096]; // where compiled shaders are kept, so that a game starts faster the next time

static void said(void* user, const char* message) {
	(void) user;
	if (log_cb) {
		log_cb(RETRO_LOG_WARN, "arqVB: gfx: %s\n", message);
	}
}

static void stop(void) {
	gpuDestroy(gpu);
	gpu = NULL;
	if (device) {
		gfxDestroy(device);
	}
	device = NULL;
}

static void start(GfxDevice* on, char* error, size_t errorSize) {
	device = on;
	gpu = device ? gpuCreate(device, error, errorSize) : NULL;
	if (!gpu && log_cb) {
		log_cb(RETRO_LOG_ERROR, "arqVB: the GPU renderer didn't start: %s. The software picture is shown.\n", error);
	}
}

static void* function(const char* name) {
	return (void*) hw.get_proc_address(name);
}

static void glReset(void) {
	char error[256] = "";
	stop();
	struct GfxGlOptions const options = { .getProcAddress = function, .log = said, .cacheDirectory = cache };
	start(gfxGlCreate(&options, error, sizeof error), error, sizeof error);
}

static void vulkanReset(void) {
	char error[256] = "the frontend's Vulkan is of another version";
	const struct retro_hw_render_interface_vulkan* vulkan = NULL;
	stop();
	GfxDevice* on = NULL;
	if (environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void*) &vulkan) && vulkan &&
		vulkan->interface_type == RETRO_HW_RENDER_INTERFACE_VULKAN && vulkan->interface_version == RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION) {
		struct GfxVkOptions const options = { .log = said, .cacheDirectory = cache };
		on = gfxVkCreateLibretro(vulkan, &options, error, sizeof error);
	}
	start(on, error, sizeof error);
}

static void findCache(void) {
	const char* system = NULL;
	cache[0] = 0;
	if (environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &system) && system) {
		snprintf(cache, sizeof cache, "%s/arqVB", system);
		mkdir(cache, 0755);
		snprintf(cache, sizeof cache, "%s/arqVB/cache", system);
		mkdir(cache, 0755);
	}
}

static bool askGl(bool core) {
	hw = (struct retro_hw_render_callback) {
		.context_type = core ? RETRO_HW_CONTEXT_OPENGL_CORE : RETRO_HW_CONTEXT_OPENGLES3, .version_major = 3, .version_minor = core ? 3 : 0,
		.context_reset = glReset, .context_destroy = stop, .bottom_left_origin = true,
	};
	return environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw);
}

static bool askVulkan(void) {
	hw = (struct retro_hw_render_callback) {
		.context_type = RETRO_HW_CONTEXT_VULKAN, .version_major = VK_API_VERSION_1_0, .context_reset = vulkanReset, .context_destroy = stop,
	};
	if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw)) {
		return false;
	}
	// Where the frontend lets the core have a say in making its device, gfx asks for what it draws better with
	struct retro_hw_render_context_negotiation_interface support = { RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN, 0 };
	if (environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT, &support) && support.interface_version >= 2) {
		static const VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "arqVB", 1, "arqVB", 1, VK_API_VERSION_1_1 };
		environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE, (void*) gfxVkNegotiation(&app));
	}
	return true;
}

bool screenAsk(retro_environment_t cb, retro_log_printf_t log, enum Renderer renderer) {
	environ_cb = cb;
	log_cb = log;
	hw.context_type = RETRO_HW_CONTEXT_NONE;
	if (renderer == SOFTWARE) {
		return false;
	}
	findCache();
	if (renderer == VULKAN && askVulkan()) {
		return true;
	}
	if (renderer == OPENGL) {
		// The kind the frontend draws with itself first
		unsigned preferred = RETRO_HW_CONTEXT_NONE;
		environ_cb(RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER, &preferred);
		bool const core = preferred == RETRO_HW_CONTEXT_OPENGL_CORE || preferred == RETRO_HW_CONTEXT_OPENGL;
		if (askGl(core) || askGl(!core)) {
			return true;
		}
	}
	hw.context_type = RETRO_HW_CONTEXT_NONE;
	return false;
}

void screenFrame(void) {
	if (device && hw.context_type != RETRO_HW_CONTEXT_VULKAN) {
		gfxGlForget(device);
	}
}

bool screenDraw(const struct Vb* vb, const struct GpuView* view, int scale, retro_video_refresh_t video_cb) {
	if (!gpu || hw.context_type == RETRO_HW_CONTEXT_NONE) {
		return false;
	}
	bool const vulkan = hw.context_type == RETRO_HW_CONTEXT_VULKAN;
	int const width = VB_WIDTH * scale * (view->over ? 1 : view->parts), height = VB_HEIGHT * scale;
	GfxTexture* const target = vulkan ? gfxVkPicture(device, width, height, GFX_FORMAT_RGBA8)
		: gfxGlScreen(device, (unsigned) hw.get_current_framebuffer(), width, height);
	if (!target) {
		return false;
	}
	gpuDraw(gpu, vb, view, target, scale);
	if (vulkan) {
		gfxVkShow(device, target);
	} else {
		gfxGlPresent(device);
	}
	video_cb(RETRO_HW_FRAME_BUFFER_VALID, (unsigned) width, (unsigned) height, 0);
	return true;
}
