#pragma once

#include "InstanceGroupBench.h"

#include <MaterialSchema/MaterialVirtualTextureOutput.h>
#include <Platform/Fatal.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RuntimeVirtualTextureDraws.h>
#include <Renderer/RuntimeVirtualTextures.h>

// 페이지마다 그릴 것을 고르는 시험이 같이 쓰는 장면이다(Docs/Design/VirtualTexture 6.2절과 6.4절).
namespace rocks::virtual_texture_draws_bench {

using namespace rocks::render;
using namespace rocks::renderer_test;

inline constexpr RenderVirtualTextureId PaintedTexture{AssetId{Guid{0x5244, 1}}};
inline constexpr RenderVirtualTextureId OtherTexture{AssetId{Guid{0x5244, 2}}};
inline constexpr RenderMaterialId PaintedMaterial{SlotHandle{1, 1}};
inline constexpr RenderMaterialId PaintedMaterials[1] = {PaintedMaterial};
inline constexpr RenderMeshId LodMeshes[3] = {
    RenderMeshId{SlotHandle{1, 1}}, RenderMeshId{SlotHandle{2, 1}}, RenderMeshId{SlotHandle{3, 1}}};
inline constexpr usize NoLimit = 4096;

// 가상 텍스처에 색을 내는 머티리얼이다. 장면보다 오래 산다.
struct PaintedMaterialSource {
    explicit PaintedMaterialSource(bool twoSided) noexcept
        : material(materialAllocator, Options(twoSided)) {
    }

    static TestMaterialOptions Options(bool twoSided) noexcept {
        TestMaterialOptions options;
        options.virtualTextureOutputs =
            material::VirtualTextureOutputBit(material::MaterialVirtualTextureOutput::BaseColor);
        options.twoSided = twoSided;
        return options;
    }

    SystemAllocator materialAllocator;
    TestMaterial material;
};

// 볼륨은 X와 Y가 [0, 1600], Z가 [−100, 900] cm이고 level 0이 4 × 4 타일이다. level 0의 페이지는 한
// 변이 400 cm, 테두리가 12.5 cm다. 메시의 상자는 원점에서 (1, 2, 3)만큼 떨어지고 반 크기가 (10, 20,
// 30), 경계 구의 반지름이 37.4 cm다(상자의 대각선이 메시의 40보다 짧다).
struct DrawsBench : PaintedMaterialSource, GroupBench {
    explicit DrawsBench(bool twoSided = false, uint32 maxRows = 4096,
                        uint32 growthRows = 4096) noexcept
        : PaintedMaterialSource(twoSided), GroupBench(maxRows, growthRows), draws(allocator) {
        surface.texture = PaintedTexture;
        surface.shape.values.content = VirtualTextureContent::BaseColor;
        surface.shape.localToWorld.translation = Vec3d(0.0, 0.0, -100.0);
        surface.shape.localToWorld.scale = Vec3d(1600.0, 1600.0, 1000.0);
        surface.shape.layout.pool.tileSize = 128;
        surface.shape.layout.pool.border = 4;
        surface.shape.tiles = IntVec2(4, 4);
        surface.shape.maxLevel = 2;
        ready =
            ready && material.ready && materials.table.Add(PaintedMaterial, material.Desc()).IsOk();
        for (const RenderMeshId id : LodMeshes) {
            ready = ready && meshes.Add(id, mesh).IsOk();
        }
    }

    RenderInstanceAdd
    Painted(uint32 index, const Vec3d& position,
            RenderInstanceKind kind = RenderInstanceKind::StaticMesh) const noexcept {
        RenderInstanceAdd add{GroupId(index), Desc(Mat4d::Translation(position), kind)};
        add.desc.sectionMaterials = PaintedMaterials;
        add.desc.virtualTexture.textures = Span<const RenderVirtualTextureId>(&PaintedTexture, 1);
        return add;
    }

    bool AddAll(Span<const RenderInstanceAdd> adds) noexcept {
        SceneChangeList changes;
        changes.adds = adds;
        return Apply(changes);
    }

    bool AddOne(const RenderInstanceAdd& add) noexcept {
        return AddAll(Span<const RenderInstanceAdd>(&add, 1));
    }

    // index 행에 lods 번호의 목록을 준다. 메시는 LodMeshes를 순서대로 쓴다.
    bool SendLods(uint32 index, Span<const uint32> lods) noexcept {
        RenderVirtualTextureLod entries[3];
        for (usize entry = 0; entry < lods.Size(); ++entry) {
            entries[entry] =
                RenderVirtualTextureLod{lods[entry], LodMeshes[entry], PaintedMaterials};
        }

        const RenderVirtualTextureLods list{
            GroupId(index), Span<const RenderVirtualTextureLod>(entries, lods.Size())};
        SceneChangeList changes;
        changes.virtualTextureLods = Span<const RenderVirtualTextureLods>(&list, 1);
        return Apply(changes);
    }

    Result<void> Build(Span<const VirtualTexturePage> pages, usize maxIndices,
                       Allocator& scratch) noexcept {
        draws.Clear();
        const RuntimeVirtualTextureDrawSource source{scene, gpu, meshes, materials.table, handles};
        return AppendRuntimeVirtualTextureDraws(source, surface, pages, maxIndices, scratch, draws);
    }

    // page 하나에 그리는 묶음이다.
    Span<const InstanceBatch> Page(const VirtualTexturePage& page,
                                   usize maxIndices = NoLimit) noexcept {
        if (!Build(Span<const VirtualTexturePage>(&page, 1), maxIndices, allocator) ||
            draws.pages.Size() != 1) {
            platform::Fatal("Test page draws could not be built");
        }

        return draws.batches.View().Slice(draws.pages[0].firstBatch, draws.pages[0].batchCount);
    }

    bool Draws(const VirtualTexturePage& page) noexcept {
        return !Page(page).IsEmpty();
    }

    // indices의 position번째가 장면 행 row인가다.
    bool IsRow(usize position, uint32 row) const noexcept {
        return position < draws.indices.Size() && draws.indices[position] == gpu.GpuRowOf(row);
    }

    RenderHandleTable handles{materialAllocator};
    RuntimeVirtualTextureSurface surface;
    RuntimeVirtualTextureDraws draws;
};

} // namespace rocks::virtual_texture_draws_bench
