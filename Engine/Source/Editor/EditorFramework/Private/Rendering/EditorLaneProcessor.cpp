#include "EditorLaneProcessor.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <UiWindowHost/Rendering/StandaloneShaderHost.h>
#include <UiWindowHost/Rendering/StandaloneUiLaneProcessor.h>

namespace rocks::editor {

namespace {

// 장면 렌더러 기술이다(37.10절 1 — Sandbox ScreenRenderer와 같다).
render::RendererDesc
MakeEditorRendererDesc(WorkerScheduler& scheduler,
                       const render::RendererStartupSettings& startup) noexcept {
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    render::RendererGpuDesc gpuDesc;
    render::ApplyRendererStartupSettings(startup, desc, gpuDesc);
    return desc;
}

// 머티리얼 noise 시스템 텍스처는 내장 팩에서 온다(Renderer 21.13절 — 팩은 resources가 갖고 장면
// 렌더러보다 먼저 생기고 늦게 사라진다).
render::RendererGpuDesc
MakeEditorRendererGpuDesc(render::EngineRenderResources& resources,
                          const render::RendererStartupSettings& startup) noexcept {
    render::RendererDesc rendererDesc;
    render::RendererGpuDesc desc;
    render::ApplyRendererStartupSettings(startup, rendererDesc, desc);
    desc.builtinResources = &resources.Builtins();
    return desc;
}

} // namespace

EditorLaneProcessor::EditorLaneProcessor(Allocator& allocator,
                                         const render::SharedConstantSlotTable& slots,
                                         const render::RendererStartupSettings& startup) noexcept
    : slots_(slots), resources_(allocator), ui_(allocator), scheduler_(allocator),
      scenes_(allocator, MakeEditorRendererDesc(scheduler_, startup),
              MakeEditorRendererGpuDesc(resources_, startup)),
      texturePreview_(allocator) {
}

Result<void> EditorLaneProcessor::OnLaneStart(render::RenderLaneContext& context) noexcept {
    graphics::Device& device = context.Device();
    if (auto opened = ui::StandaloneShaderHost::OpenShaders(resources_, device); !opened) {
        Log::Error(LogEditorFramework, "The editor shader set could not be opened: {Problem}",
                   resources_.Problem());
        return opened;
    }

    // 집합 소스로 연다 — 감시 재컴파일의 셰이더 교체를 UI 프레임마다 받는다(SSD76).
    // 창은 UE Slate처럼 감마 공간에서 섞는다(UiToolkit 53.8절).
    if (auto opened = ui_.Open(device, resources_, graphics::PixelFormat::RGBA8Unorm); !opened) {
        Log::Error(LogEditorFramework, "The editor UI renderer could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
        return opened;
    }

    // 자원 판이다: 장면 프레임 맨 앞에서도 셰이더 교체를 받고 Project 집합 교체(epoch)를 따른다.
    if (auto opened = scenes_.Open(context, resources_, slots_); !opened) {
        Log::Error(LogEditorFramework, "The editor scene renderer could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
        return opened;
    }

    // 자원 판이다: 셰이더 교체를 따른다.
    if (auto opened = texturePreview_.Open(context, resources_); !opened) {
        Log::Error(LogEditorFramework, "The texture preview renderer could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
        return opened;
    }

    return Result<void>::Success();
}

void EditorLaneProcessor::OnLaneStop(render::RenderLaneContext& context) noexcept {
    texturePreview_.Close();
    scenes_.Close(context);
    ui_.Close(context.Device());
    resources_.Retire(context.Device());
}

render::RenderLanePump EditorLaneProcessor::Pump() noexcept {
    return ui::StandaloneUiLaneProcessor::Pump();
}

} // namespace rocks::editor
