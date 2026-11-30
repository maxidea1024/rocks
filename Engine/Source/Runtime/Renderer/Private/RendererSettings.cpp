#include <Renderer/RendererSettings.h>

#include <Config/CVar.h>
#include <Renderer/GpuScene.h>
#include <Shared/GpuSceneLayout.h>

namespace rocks::render {

namespace renderer_settings_detail {

constinit cvar::BootCVar<int32> GpuSceneMaxInstancesVar =
    cvar::Boot("render.gpu_scene.max_instances", static_cast<int32>(DefaultGpuSceneMaxInstances))
        .Help("Maximum GPU Scene instance rows per scene (11 float4 each). The device typed buffer "
              "limit can lower it further.")
        .Range(1, static_cast<int32>(MaxGpuSceneInstancesSetting));

} // namespace renderer_settings_detail

Result<void> RegisterRendererSettings(config::ConfigContext& context) noexcept {
    return context.Register(renderer_settings_detail::GpuSceneMaxInstancesVar);
}

uint32 GpuSceneMaxInstancesSetting() noexcept {
    return static_cast<uint32>(renderer_settings_detail::GpuSceneMaxInstancesVar.Get());
}

uint32 GpuSceneCapacityFor(uint32 texelBufferElements) noexcept {
    const uint32 deviceRows = texelBufferElements / GpuSceneInstanceFloat4Count;
    const uint32 setting = GpuSceneMaxInstancesSetting();
    return deviceRows < setting ? deviceRows : setting;
}

} // namespace rocks::render
