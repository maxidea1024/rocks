#include <Renderer/PolyteFallbackRows.h>

#include <Core/Algorithms.h>
#include <Renderer/GpuScene.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RenderScene.h>
#include <Renderer/SceneInstance.h>
#include <Shared/PolyteVisibilityLayout.h>

#include "RowInstances.h"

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
    {PolyteFallbackReason::Shaders, Color(245, 245, 245, 255), "A material has no Polyte shaders"}};

static_assert(sizeof(Styles) / sizeof(Styles[0]) == PolyteFallbackReasonCount);

const ReasonStyle& StyleOf(PolyteFallbackReason reason) noexcept {
    return Styles[static_cast<uint32>(reason)];
}

uint32 PackedColorOf(PolyteFallbackReason reason) noexcept {
    return StyleOf(reason).color.ToPackedABGR();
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
        const RowInstances drawn(scene, *inputs.gpuScene, inputs.rows.instances, row, 0, false);
        const uint32 count = drawn.Count(InstanceFacing::Any);
        out.counts[static_cast<uint32>(reason)] += drawn.IsGroup() ? count : 1;
        if (auto reserved = boxes.TryEnsureCapacity(boxes.Size() + count); !reserved) {
            return reserved;
        }

        const uint32 firstRow = drawn.IsGroup() ? inputs.gpuScene->GroupRowsOf(row).first
                                                : inputs.gpuScene->GpuRowOf(row);
        drawn.ForEach([&](uint32 gpuRow, bool) noexcept {
            const Vec3d extent =
                SceneInstanceWorldBounds(scene, SceneInstance{row, gpuRow - firstRow}).boxExtent;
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
