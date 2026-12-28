#pragma once

#include "RendererTestMaterials.h"
#include "TerrainFieldTestDesc.h"

#include <Base/Types.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainFieldScene.h>

// 전역 거리장의 지형 목록을 쓰는 시험들이 함께 쓰는 장면이다(Docs/Design/Renderer 37.5s절 7).
namespace terrain_field_test {

inline constexpr render::RenderSceneId FieldSceneId{14, 1, 0};

// 지형 표와 텍스처 핸들 표를 함께 갖는다.
struct FieldBench {
    explicit FieldBench(uint32 capacity = 16) noexcept
        : meshes(allocator), materials(allocator), scene(allocator, FieldSceneId), table(allocator),
          gpu(allocator, render::GpuSceneDesc{capacity, 2}), handles(allocator), field(allocator) {
        ready = materials.ready;
    }

    ~FieldBench() {
        table.Clear(materials);
    }

    // 아직 준비되지 않은 텍스처다.
    render::RenderTextureRef Texture() noexcept {
        auto handle = handles.Reserve(render::RenderResourceKind::Texture);
        return handle ? render::RenderTextureRef{handle.Value().slot} : render::RenderTextureRef{};
    }

    bool MakeReady(render::RenderTextureRef texture) noexcept {
        ++deviceTextures;
        return handles
            .BindTexture(render::RenderHandle{texture.slot},
                         graphics::TextureHandle{SlotHandle{deviceTextures, 1}})
            .IsOk();
    }

    render::RenderTextureRef ReadyTexture() noexcept {
        const render::RenderTextureRef texture = Texture();
        return MakeReady(texture) ? texture : render::RenderTextureRef{};
    }

    bool Apply(const render::SceneChangeList& changes) noexcept {
        ++frame;
        if (!table.Reserve(changes)) {
            return false;
        }

        table.Apply(changes, materials, gpu);
        if (!gpu.Update(scene, meshes, frame)) {
            return false;
        }

        gpu.MarkUploaded();
        return true;
    }

    bool Add(uint32 row, const render::TerrainRenderDesc& desc) noexcept {
        const render::RenderTerrainAdd adds[] = {{TerrainId(row), desc}};
        render::SceneChangeList changes;
        changes.terrainAdds = adds;
        return Apply(changes);
    }

    bool Replace(uint32 row, const render::TerrainRenderDesc& desc) noexcept {
        const render::RenderTerrainUpdate updates[] = {{TerrainId(row), desc}};
        render::SceneChangeList changes;
        changes.terrainUpdates = updates;
        return Apply(changes);
    }

    bool Remove(uint32 row) noexcept {
        const render::RenderTerrainId removes[] = {TerrainId(row)};
        render::SceneChangeList changes;
        changes.terrainRemoves = removes;
        return Apply(changes);
    }

    // 한 프레임이다: 목록을 고치고 텍스처의 준비를 적는다. 준비는 다음 프레임에 든다.
    bool Frame(const render::TerrainFieldInput& input = {}) noexcept {
        const bool updated = field.Update(table, input).IsOk();
        field.UpdateReadiness(handles);
        return updated;
    }

    bool IsQuiet() const noexcept {
        return field.ModifiedBounds().IsEmpty() && !field.EverythingChanged();
    }

    SystemAllocator allocator;
    render::RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    render::RenderScene scene;
    render::RenderTerrainTable table;
    render::GpuScene gpu;
    render::RenderHandleTable handles;
    render::TerrainFieldScene field;
    uint64 frame = 0;
    uint32 deviceTextures = 0;
    bool ready = false;
};

} // namespace terrain_field_test
