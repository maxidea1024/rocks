#pragma once

#include "InstanceGroupBench.h"
#include "RendererTestInstances.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialVirtualTextureOutput.h>
#include <RenderData/RenderCustomPrimitiveDataUpdate.h>
#include <RenderData/RenderIds.h>
#include <RenderData/SceneChangeList.h>

// custom primitive data 시험이 같이 쓰는 값과 장면이다(Docs/Design/Renderer 58장).
namespace rocks::renderer_test {

// 그림자의 모양이 머티리얼을 읽는 Masked 머티리얼과, 가상 텍스처에 색을 내는 머티리얼이다.
// 장면보다 오래 산다.
struct CustomDataMaterials {
    CustomDataMaterials() noexcept
        : masked(materialAllocator, MaskedOptions()), painted(materialAllocator, PaintedOptions()),
          displaced(materialAllocator, DisplacedOptions()) {
    }

    static TestMaterialOptions MaskedOptions() noexcept {
        TestMaterialOptions options;
        options.blendMode = BlendMode::Masked;
        options.usesOpacityMask = true;
        options.shaderSet = 0x5B;
        return options;
    }

    static TestMaterialOptions PaintedOptions() noexcept {
        TestMaterialOptions options;
        options.virtualTextureOutputs =
            material::VirtualTextureOutputBit(material::MaterialVirtualTextureOutput::BaseColor);
        options.shaderSet = 0x5C;
        return options;
    }

    // 불투명하지만 Polyte가 표면을 밀어 그린다.
    static TestMaterialOptions DisplacedOptions() noexcept {
        TestMaterialOptions options;
        options.usesDisplacement = true;
        options.shaderSet = 0x5D;
        return options;
    }

    SystemAllocator materialAllocator;
    TestMaterial masked;
    TestMaterial painted;
    TestMaterial displaced;
};

inline constexpr render::RenderMaterialId CustomDataMasked{SlotHandle{1, 1}};
inline constexpr render::RenderMaterialId CustomDataPainted{SlotHandle{2, 1}};
inline constexpr render::RenderMaterialId CustomDataDisplaced{SlotHandle{3, 1}};
inline constexpr render::RenderMaterialId CustomDataMaskedSections[1] = {CustomDataMasked};
inline constexpr render::RenderMaterialId CustomDataPaintedSections[1] = {CustomDataPainted};
inline constexpr render::RenderMaterialId CustomDataDisplacedSections[1] = {CustomDataDisplaced};
inline constexpr render::RenderVirtualTextureId CustomDataTexture{AssetId{Guid{0x4350, 1}}};

// 장면, GPU Scene과 장치 버퍼 사본에 값을 가진 물체를 넣고 값을 바꾼다.
//
//   CustomDataBench bench;
//   const float values[] = {1.0f, 2.0f};
//   REQUIRE(bench.AddOne(bench.WithValues(0, values)));
//   REQUIRE(bench.Send(0, {}));
struct CustomDataBench : CustomDataMaterials, GroupBench {
    explicit CustomDataBench(uint32 maxRows = 4096, uint32 growthRows = 4096) noexcept
        : GroupBench(maxRows, growthRows) {
        ready = ready && masked.ready && painted.ready && displaced.ready &&
                materials.table.Add(CustomDataMasked, masked.Desc()).IsOk() &&
                materials.table.Add(CustomDataPainted, painted.Desc()).IsOk() &&
                materials.table.Add(CustomDataDisplaced, displaced.Desc()).IsOk();
    }

    render::RenderInstanceAdd WithValues(uint32 index, Span<const float> floats,
                                         uint32 generation = 1) const noexcept {
        render::RenderInstanceAdd add{
            InstanceId(index, generation),
            Desc(Mat4d::Identity(), render::RenderInstanceKind::StaticMesh)};
        add.desc.flags = PlainInstanceFlags;
        add.desc.customPrimitiveData = floats;
        return add;
    }

    bool AddAll(Span<const render::RenderInstanceAdd> adds) noexcept {
        render::SceneChangeList changes;
        changes.adds = adds;
        return Apply(changes);
    }

    bool AddOne(const render::RenderInstanceAdd& add) noexcept {
        return AddAll(Span<const render::RenderInstanceAdd>(&add, 1));
    }

    bool Send(uint32 index, Span<const float> floats, uint32 generation = 1) noexcept {
        const render::RenderCustomPrimitiveDataUpdate update{InstanceId(index, generation), floats};
        render::SceneChangeList changes;
        changes.customPrimitiveDataUpdates =
            Span<const render::RenderCustomPrimitiveDataUpdate>(&update, 1);
        return Apply(changes);
    }

    bool RemoveOne(uint32 index, uint32 generation = 1) noexcept {
        const render::RenderInstanceId id = InstanceId(index, generation);
        render::SceneChangeList changes;
        changes.removes = Span<const render::RenderInstanceId>(&id, 1);
        return Apply(changes);
    }

    bool Idle() noexcept {
        return Apply(render::SceneChangeList{});
    }

    // 행의 지금 값과 이전 값이 차례로 current와 previous인가다. 값이 없는 행은 빈 목록과 같다.
    bool Holds(uint32 row, Span<const float> current, Span<const float> previous) const noexcept {
        const render::RowCustomPrimitiveData* data = scene.CustomPrimitiveData(row);
        return data == nullptr ? current.IsEmpty() && previous.IsEmpty()
                               : Same(data->Current(), current) && Same(data->Previous(), previous);
    }

    static bool Same(Span<const float> left, Span<const float> right) noexcept {
        bool same = left.Size() == right.Size();
        for (usize index = 0; same && index < left.Size(); ++index) {
            same = left[index] == right[index];
        }

        return same;
    }
};

} // namespace rocks::renderer_test
