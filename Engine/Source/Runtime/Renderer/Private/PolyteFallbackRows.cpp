#include <Renderer/PolyteFallbackRows.h>

#include <Core/Algorithms.h>
#include <Platform/PlatformMath.h>
#include <Renderer/GpuInstanceGroups.h>
#include <Renderer/GpuScene.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/RenderScene.h>
#include <Renderer/SceneInstance.h>
#include <Renderer/VisibleInstances.h>
#include <Shared/PolyteVisibilityLayout.h>

namespace rocks::render {

namespace polyte_fallback_rows_file {

static_assert(sizeof(PolyteFallbackBox) == polyte_layout::PolyteFallbackBoxWords * sizeof(uint32));

struct SizedBox {
    PolyteFallbackBox box;
    double volume = 0.0;
};

struct ReasonStyle {
    PolyteFallbackReason reason;
    Color color;
    const char* name;
};

constexpr ReasonStyle Styles[] = {
    {PolyteFallbackReason::None, Color(0, 255, 0, 255), ""},
    {PolyteFallbackReason::Off, Color(128, 128, 128, 255), "Polyte is off in this view"},
    {PolyteFallbackReason::NotStaticMesh, Color(0, 200, 200, 255), "Not a static mesh"},
    {PolyteFallbackReason::NoData, Color(230, 30, 30, 255), "The mesh has no Polyte data"},
    {PolyteFallbackReason::NotLoaded, Color(240, 220, 40, 255), "Pages are not loaded yet"},
    {PolyteFallbackReason::Component, Color(60, 110, 255, 255), "Turned off by the component"},
    {PolyteFallbackReason::Material, Color(230, 60, 230, 255),
     "A material is not supported or not ready"},
    {PolyteFallbackReason::Masked, Color(255, 140, 20, 255), "Masked materials are off"},
    {PolyteFallbackReason::Shaders, Color(245, 245, 245, 255), "A material has no Polyte shaders"},
    {PolyteFallbackReason::Lightmap, Color(140, 90, 40, 255), "The instance has a lightmap"}};

static_assert(sizeof(Styles) / sizeof(Styles[0]) == PolyteFallbackReasonCount);

const ReasonStyle& StyleOf(PolyteFallbackReason reason) noexcept {
    return Styles[static_cast<uint32>(reason)];
}

uint32 PackedColorOf(PolyteFallbackReason reason) noexcept {
    return StyleOf(reason).color.ToPackedABGR();
}

// row가 이 화면에 그리는 인스턴스마다 body(자리)를 부른다. 낱개 행의 자리는 0이다. chunk는 거리의
// 경계에 걸칠 수 있으므로 인스턴스의 거리는 정점 셰이더처럼 하나씩 잰다.
template <typename Body>
void ForEachViewInstance(const PolyteFallbackInputs& inputs, uint32 row, Body&& body) noexcept {
    const RenderScene& scene = *inputs.scene;
    const RenderInstanceGroup* const group = scene.InstanceGroup(row);
    if (group == nullptr) {
        body(0u);
        return;
    }

    const shader::ShaderFloat4 distances =
        InstanceGroupDistances(group->Values(), scene.ViewDistanceScale());
    const bool measures =
        inputs.distanceCamera != nullptr && (distances.z > 0.0f || distances.w > 0.0f);
    ForEachDrawnChunk(
        *group, inputs.rows.instances, row, [&](uint32 chunk, uint32, uint64 wanted) noexcept {
            for (uint64 slots = group->OccupiedMask(chunk) & wanted; slots != 0;
                 slots &= slots - 1) {
                const uint32 slot =
                    chunk * InstanceChunkSlots +
                    static_cast<uint32>(platform::PlatformMath::CountTrailingZeros64(slots));
                if (measures) {
                    const Vec3d offset =
                        SceneInstanceWorldBounds(scene, SceneInstance{row, slot}).origin -
                        *inputs.distanceCamera;
                    if (!IsInstanceInDrawDistance(distances, Dot(offset, offset))) {
                        continue;
                    }
                }

                body(slot);
            }
        });
}

} // namespace polyte_fallback_rows_file

using namespace polyte_fallback_rows_file;

Color PolyteFallbackColorOf(PolyteFallbackReason reason) noexcept {
    return StyleOf(reason).color;
}

const char* PolyteFallbackNameOf(PolyteFallbackReason reason) noexcept {
    return StyleOf(reason).name;
}

Result<void> CollectPolyteFallbacks(const PolyteFallbackInputs& inputs,
                                    PolyteFallbackRows& out) noexcept {
    out.boxes.Clear();
    for (uint32& count : out.counts) {
        count = 0;
    }

    const RenderScene& scene = *inputs.scene;
    const PolyteRowSource source(scene, *inputs.gpuScene, *inputs.meshes, *inputs.polyte);
    Array<SizedBox> boxes(out.boxes.GetAllocator());
    for (const uint32 row : inputs.rows.rows) {
        if (scene.Kind(row) == RenderInstanceKind::Particles ||
            (scene.Flags(row) & RenderInstanceNoMainPass) != 0) {
            continue;
        }

        // 행에 이유가 없는데 보통 메시로 그렸으면 화면의 조건 때문이다.
        PolyteFallbackReason reason =
            inputs.viewDrawsPolyte ? source.FallbackReasonOf(row) : PolyteFallbackReason::Off;
        reason = reason == PolyteFallbackReason::None ? PolyteFallbackReason::Off : reason;
        const uint32 most = CandidatesOfRow(scene, inputs.rows.instances, row);
        if (auto reserved = boxes.TryEnsureCapacity(boxes.Size() + most); !reserved) {
            return reserved;
        }

        ForEachViewInstance(inputs, row, [&](uint32 slot) noexcept {
            ++out.counts[static_cast<uint32>(reason)];
            const SceneInstance instance{row, slot};
            const uint32 gpuRow = SceneInstanceGpuRow(*inputs.gpuScene, instance);
            if (gpuRow == NoGpuSceneRow) {
                return;
            }

            const Vec3d extent = SceneInstanceWorldBounds(scene, instance).boxExtent;
            (void)boxes.TryPushBack(SizedBox{PolyteFallbackBox{gpuRow, PackedColorOf(reason)},
                                             extent.x * extent.y * extent.z});
        });
    }

    algo::Sort(boxes.View(), [](const SizedBox& a, const SizedBox& b) noexcept {
        return a.volume != b.volume ? a.volume > b.volume : a.box.gpuRow < b.box.gpuRow;
    });
    if (auto reserved = out.boxes.TryEnsureCapacity(boxes.Size()); !reserved) {
        return reserved;
    }

    for (const SizedBox& sized : boxes) {
        (void)out.boxes.TryPushBack(sized.box);
    }

    return Result<void>::Success();
}

} // namespace rocks::render
