// WasmWebGpu.hpp
//
// The WebGPU flavor of the bundle (scripts/build_wasm.sh --flavor webgpu, PROJECTM_WEBGPU): the
// context a host draws with instead of a WebGL one. Only WasmHost.hpp includes this; the other
// flavors do not compile it. See docs/EMSCRIPTEN.md "The WebGPU flavor".
#pragma once

#include <Renderer/Device/RenderDevice.hpp>

#include <projectM-4/render_webgpu.h>

#include <cstdint>
#include <memory>

struct WasmHost;

// kInit* code (WasmWebGLContext.hpp): the page stored no GPUDevice on the canvas, or the canvas
// cannot give a 'webgpu' context (it already has a WebGL one).
constexpr int kInitWebGpuUnavailable = 10;

struct WasmWebGpuContext {
    projectm_webgpu_context_handle context = nullptr;
    //! Draws the host's own passes (the crossfade compositor, clears) with the context's handles.
    std::unique_ptr<libprojectM::Renderer::Device::IRenderDevice> device;
    //! What takes the place of the canvas's framebuffer 0: a frame is drawn here, and
    //! WasmWebGpuPresent() copies it into the canvas, the right way up.
    libprojectM::Renderer::Device::RenderTargetHandle canvas;
    int width = 0;
    int height = 0;
    bool hdr = false; //!< The canvas is an HDR one (hdrOutput, and the browser has them).
    //! context_lost() ran: the page has to store a new device on the canvas before the next init().
    bool lost = false;
};

// InitHost()'s context step: imports the GPUDevice the page stored on the host's canvas. Returns 0
// or a kInit* code, already reported.
int WasmWebGpuCreateContext(WasmHost& host);

// Everything the host drew with is gone afterwards; release what was created on it first.
void WasmWebGpuDestroyContext(WasmHost& host);

// Gives the canvas, and the target frames are drawn into, a new size. The target starts out black.
void WasmWebGpuResizeCanvas(WasmHost& host, int width, int height);

// Shows the frame in host.webgpu.canvas on the page.
void WasmWebGpuPresent(WasmHost& host);
