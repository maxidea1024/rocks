#include <Renderer/TerrainPolyteChoice.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace terrain_polyte_choice_file {

// 자기 머티리얼 대신 다른 것으로 그리는 섹션이 있는가다. 머티리얼이 null인 섹션은 heightmap도 엔진
// 기본으로 그리므로 세지 않는다.
bool HasReplacedMaterial(const RenderScene& scene, uint32 sceneRow) noexcept {
    const Span<const RenderMaterialId> materials = scene.SectionMaterials(sceneRow);
    const Span<const RenderScene::SectionState> states = scene.SectionStates(sceneRow);
    for (usize section = 0; section < states.Size(); ++section) {
        if (!materials[section].IsNull() && states[section].choice != SectionMaterialChoice::Own) {
            return true;
        }
    }

    return false;
}

// 이 가운데 하나라도 있으면 어떤 view나 그림자가 그 메시만 뺀다. 지형 행에는 같은 설정이 없으므로
// 그 자리에는 아무것도 남지 않는다.
constexpr uint32 PartlyDrawnFlags = RenderInstanceNoMainPass | RenderInstanceNoReflectionCapture |
                                    RenderInstanceCastInsetShadow | RenderInstanceSelfShadowOnly;

bool CanDraw(const RenderScene& scene, const PolyteRowSource& source, uint32 sceneRow) noexcept {
    const uint32 flags = scene.Flags(sceneRow);
    return (flags & RenderInstanceVisible) != 0 && (flags & PartlyDrawnFlags) == 0 &&
           scene.HasInstances(sceneRow) && scene.DrawDistance(sceneRow).IsUnlimited() &&
           source.Draws(sceneRow) && !HasReplacedMaterial(scene, sceneRow);
}

// 메시가 이 component를 모든 view와 그림자에서 똑같이 대신할 수 있는가다.
bool IsReplaceable(const TerrainRenderDesc& desc, uint32 meshFlags) noexcept {
    return desc.visibleInMainPass && desc.maxDrawDistance <= 0.0 &&
           desc.castShadow == ((meshFlags & RenderInstanceCastShadow) != 0);
}

} // namespace terrain_polyte_choice_file

using namespace terrain_polyte_choice_file;

TerrainPolyteChoice::TerrainPolyteChoice(Allocator& allocator) noexcept
    : members_(allocator), drawn_(allocator), replaced_(allocator), reports_(allocator) {
}

Result<void> TerrainPolyteChoice::ReportPlainInstances(RenderSceneId scene, uint32 count) noexcept {
    usize index = 0;
    while (index < reports_.Size() && !(reports_[index].scene == scene)) {
        ++index;
    }

    if (index == reports_.Size()) {
        if (count == 0) {
            return Result<void>::Success();
        }

        if (auto pushed = reports_.TryPushBack(PlainReport{scene, 0}); !pushed) {
            return pushed;
        }
    }

    if (count != 0 && count != reports_[index].count) {
        Log::Error(LogRenderer,
                   "{Count} terrain components name a Polyte instance without "
                   "RenderInstancePolyteOnly; both the instance and the terrain are drawn",
                   count);
    }

    reports_[index].count = count;
    return Result<void>::Success();
}

void TerrainPolyteChoice::RemoveScene(RenderSceneId scene) noexcept {
    for (usize index = 0; index < reports_.Size(); ++index) {
        if (reports_[index].scene == scene) {
            (void)reports_.TryRemoveAt(index);
            return;
        }
    }
}

Result<void> TerrainPolyteChoice::Update(const RenderScene& scene, const PolyteRowSource& source,
                                         bool enabled) noexcept {
    members_.Clear();
    drawn_.Clear();
    replaced_.Clear();
    const RenderTerrainTable& terrains = scene.Terrains();
    const VirtualTexturePrimitives& virtualTextureRows = scene.TerrainVirtualTextures().Rows();
    uint32 plain = 0;
    for (uint32 row = 0; row < terrains.RowCount(); ++row) {
        if (!terrains.IsRowAlive(row)) {
            continue;
        }

        const RenderInstanceId instance = terrains.Desc(row).polyteInstance;
        if (instance.IsNull() || !scene.IsAlive(instance)) {
            continue;
        }

        const uint32 sceneRow = instance.slot.index;
        if ((scene.Flags(sceneRow) & RenderInstancePolyteOnly) == 0) {
            ++plain;
            continue;
        }

        if (auto pushed = members_.TryPushBack(Member{sceneRow, row}); !pushed) {
            members_.Clear();
            return pushed;
        }
    }

    if (auto reported = ReportPlainInstances(scene.Id(), plain); !reported) {
        members_.Clear();
        return reported;
    }

    if (!enabled || !source.IsActive() || members_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto sized = replaced_.TryResize(terrains.RowCount()); !sized) {
        return sized;
    }

    algo::Sort(members_.View(), [](const Member& left, const Member& right) noexcept {
        return left.sceneRow < right.sceneRow;
    });
    for (usize begin = 0; begin < members_.Size();) {
        const uint32 sceneRow = members_[begin].sceneRow;
        const uint32 meshFlags = scene.Flags(sceneRow);
        bool replaceable = true;
        usize end = begin;
        for (; end < members_.Size() && members_[end].sceneRow == sceneRow; ++end) {
            const uint32 terrainRow = members_[end].terrainRow;
            // 덧그리는 편집 표시는 heightmap과 깊이가 같아야 한다. view마다 따로 빼는 component가
            // 있으면 묶음의 모양이 view마다 다르다(Docs/Design/VirtualTexture 8.2절).
            replaceable = replaceable && !terrains.EditorDisplays().Has(terrainRow) &&
                          !virtualTextureRows.HidesPerView(terrainRow) &&
                          IsReplaceable(terrains.Desc(terrainRow), meshFlags);
        }

        if (replaceable && CanDraw(scene, source, sceneRow)) {
            if (auto pushed = drawn_.TryPushBack(sceneRow); !pushed) {
                drawn_.Clear();
                replaced_.Clear();
                return pushed;
            }

            for (usize index = begin; index < end; ++index) {
                replaced_[members_[index].terrainRow] = true;
            }
        }

        begin = end;
    }

    return Result<void>::Success();
}

bool TerrainPolyteChoice::DrawsInstance(uint32 sceneRow) const noexcept {
    return algo::BinarySearch(drawn_.View(), sceneRow) != algo::NotFound;
}

void TerrainPolyteChoice::FilterInstances(const RenderScene& scene, bool usesPolyte,
                                          Array<uint32>& rows) const noexcept {
    usize kept = 0;
    for (const uint32 row : rows) {
        const bool polyteOnly = (scene.Flags(row) & RenderInstancePolyteOnly) != 0;
        if (!polyteOnly || (usesPolyte && DrawsInstance(row))) {
            rows[kept++] = row;
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)rows.TryResize(kept);
}

void TerrainPolyteChoice::FilterTerrain(bool usesPolyte, Array<uint32>& rows) const noexcept {
    if (!usesPolyte || drawn_.IsEmpty()) {
        return;
    }

    usize kept = 0;
    for (const uint32 row : rows) {
        if (!ReplacesTerrain(row)) {
            rows[kept++] = row;
        }
    }

    (void)rows.TryResize(kept);
}

} // namespace rocks::render
