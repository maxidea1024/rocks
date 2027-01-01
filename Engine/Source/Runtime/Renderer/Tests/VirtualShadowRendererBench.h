#pragma once

#include "RendererTestMaterials.h"
#include "VirtualShadowTestSettings.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/LightGrid.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/RendererVirtualShadows.h>
#include <Renderer/ShadowSetup.h>
#include <Task/WorkerScheduler.h>

// 가상 그림자를 켠 렌더러로 물체 셋과 광원 셋(해, spot, point)을 보는 시험의 장면이다. GPU는 쓰지
// 않는다.
//
// 사용 예:
//   Bench bench(allocator);
//   bench.lights[SpotRow].castShadows = false;
//   REQUIRE(bench.surface.ready && bench.Start());
//   CHECK(bench.ReadsVirtual(0, SunRow));
namespace rocks::virtual_shadow_renderer_bench {

using render::NoVirtualShadow;
using render::RendererVirtualShadows;
using render::RenderLightDesc;
using render::RenderLightKind;
using render::RenderPath;
using render::RenderViewMode;
using render::ShadowViewKind;

inline constexpr render::RenderSceneId Scene{31, 1, 0};
inline constexpr render::RenderMeshId Mesh{SlotHandle{0, 1}};
inline constexpr render::RenderMaterialId Surface{SlotHandle{0, 1}};
inline constexpr uint32 InstanceCount = 3;

// 광원의 행이다.
inline constexpr uint32 SunRow = 0;
inline constexpr uint32 SpotRow = 1;
inline constexpr uint32 PointRow = 2;
inline constexpr uint32 LightCount = 3;

inline RenderLightDesc Sun() noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Directional;
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.castShadows = true;
    return light;
}

// 물체들을 위에서 비춘다.
inline RenderLightDesc Local(RenderLightKind kind, double radius) noexcept {
    RenderLightDesc light;
    light.kind = kind;
    light.position = Vec3d(1000.0, 0.0, 600.0);
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.attenuationRadius = radius;
    light.castShadows = true;
    if (kind == RenderLightKind::Spot) {
        light.cosOuterCone = 0.3f;
        light.invCosConeDifference = 10.0f;
    }

    return light;
}

// 구운 그림자 mask를 읽는 광원으로 바꾼다.
inline void MakeStationary(RenderLightDesc& light) noexcept {
    light.mobility = render::RenderLightMobility::Stationary;
    light.castStaticShadows = true;
    light.precomputedValid = true;
    light.shadowMapChannel = 0;
}

// 물체 셋과 광원 셋(해, spot, point)을 보는 화면들이다.
struct Bench {
    explicit Bench(Allocator& memory,
                   const renderer_test::TestMaterialOptions& options = {}) noexcept
        : scheduler(system), renderer(memory, {&scheduler, render::DefaultFrameSlots}),
          surface(system, options) {
        renderer.SetMaterialContext(&context.context);
        renderer.SetVirtualShadowCaps({true});
        settings.virtualShadows = render::PlainVirtualShadowSettings();
        settings.virtualShadows.enabled = true;
        renderer.SetSystemSettings(settings);
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        mesh.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        mesh.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        mesh.sections = Span<const render::RenderMeshSection>(&section, 1);
        mesh.texCoordCount = 2;
        mesh.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        mesh.bounds.sphereRadius = 86.0;
        for (uint32 index = 0; index < 2; ++index) {
            render::ViewDesc& view = views[index];
            view.id = render::ViewId{SlotHandle{index, 1}};
            view.renderPath = RenderPath::Deferred;
            view.horizontalFov = math::HalfPi<double>;
            view.nearPlane = 10.0;
            view.renderSize = IntVec2(640, 720);
            view.bufferSize = IntVec2(1280, 720);
            view.viewRectMin = IntVec2(index == 0 ? 0 : 640, 0);
        }

        lights[SunRow] = Sun();
        lights[SpotRow] = Local(RenderLightKind::Spot, 2000.0);
        lights[PointRow] = Local(RenderLightKind::Point, 1500.0);
    }

    // 장면을 만들고 첫 프레임을 적용한다. changes에는 물체와 광원 말고 더할 것을 적는다.
    bool Start(render::SceneChangeList changes = {}) noexcept {
        const render::RenderMaterialAdd materialAdds[] = {{Surface, surface.Desc()}};
        const render::RenderMeshAdd meshAdds[] = {{Mesh, mesh}};
        render::RenderInstanceAdd adds[InstanceCount];
        for (uint32 index = 0; index < InstanceCount; ++index) {
            render::RenderInstanceDesc desc;
            desc.mesh = Mesh;
            desc.localToWorld =
                Mat4d::Translation(Vec3d(1000.0, static_cast<double>(index) * 300.0 - 300.0, 0.0));
            desc.sectionMaterials = Span<const render::RenderMaterialId>(&Surface, 1);
            desc.flags |= render::RenderInstanceCastShadow | flags[index];
            desc.worldPositionOffsetDisableDistance = worldOffsetDisableDistance;
            adds[index] = {render::RenderInstanceId{SlotHandle{index, 1}}, desc};
        }

        render::RenderLightAdd lightAdds[LightCount];
        for (uint32 index = 0; index < LightCount; ++index) {
            lightAdds[index] = {render::RenderLightId{SlotHandle{index, 1}}, lights[index]};
        }

        changes.materialAdds = materialAdds;
        changes.meshAdds = meshAdds;
        changes.adds = adds;
        changes.lightAdds = lightAdds;
        return Frame(changes);
    }

    bool Frame(const render::SceneChangeList& changes = {}) noexcept {
        render::RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes = changes;
        packet.views = Span<const render::ViewDesc>(views, viewCount);
        // 실패한 프레임의 번호도 다시 쓰지 않는다.
        return renderer.ApplyFrame(packet, ++frame).IsOk();
    }

    const RendererVirtualShadows& Virtual() const noexcept {
        return renderer.VirtualShadows();
    }

    // 이 종류와 광원의 atlas 그림자 view 수다.
    uint32 AtlasViews(ShadowViewKind kind, uint32 lightRow) const noexcept {
        uint32 count = 0;
        for (const render::ShadowViewSetup& setup : renderer.Shadows().views) {
            count += setup.kind == kind && setup.lightRow == lightRow ? 1u : 0u;
        }

        return count;
    }

    // 화면의 광원 자료에서 이 광원의 칸 하나다. 화면이 광원을 갖지 않으면 거짓이다.
    bool Cell(usize viewIndex, uint32 lightRow, usize cell,
              shader::ShaderFloat4& out) const noexcept {
        const render::RenderViewResult& view = renderer.Views()[viewIndex];
        usize slot = 0;
        for (const uint32 row : view.lights.directional) {
            if (row == lightRow) {
                out =
                    view.lightGrid.forwardLightData[slot * render::ForwardLightFloat4Count + cell];
                return true;
            }

            ++slot;
        }

        for (uint32 index = 0; index < view.lightGrid.localCount; ++index, ++slot) {
            if (view.lights.local[index] == lightRow) {
                out =
                    view.lightGrid.forwardLightData[slot * render::ForwardLightFloat4Count + cell];
                return true;
            }
        }

        return false;
    }

    float ShadowValue(usize viewIndex, uint32 lightRow) const noexcept {
        shader::ShaderFloat4 cell{};
        return Cell(viewIndex, lightRow, render::ForwardLightShadowRow, cell) ? cell.y : 0.0f;
    }

    // 화면이 이 광원을 가상 그림자로 읽고, 자료의 번호가 그 광원의 첫 맵인가다.
    bool ReadsVirtual(usize viewIndex, uint32 lightRow) const noexcept {
        const uint32 light = Virtual().LightOf(lightRow, viewIndex);
        return light != NoVirtualShadow && Virtual().Maps() != nullptr &&
               ShadowValue(viewIndex, lightRow) ==
                   render::ForwardLightVirtualShadowValue(Virtual().Maps()->FirstReadMap(light));
    }

    SystemAllocator system;
    WorkerScheduler scheduler;
    render::Renderer renderer;
    renderer_test::TestMaterialContext context;
    renderer_test::TestMaterial surface;
    render::RendererSystemSettings settings;
    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc mesh;
    render::ViewDesc views[2];
    usize viewCount = 1;
    uint64 frame = 0;
    RenderLightDesc lights[LightCount];
    uint32 flags[InstanceCount] = {};
    // 물체의 WPO를 끄는 거리(cm)다. 0이면 끄지 않는다.
    double worldOffsetDisableDistance = 0.0;
};

} // namespace rocks::virtual_shadow_renderer_bench
