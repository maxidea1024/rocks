#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <MaterialSchema/PolyteMaterialSupport.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>

#include "RenderSceneItems.h"
#include "SectionMaterialSummary.h"

// Polyte로 그릴 때만 쓰는 대체 머티리얼이다(Docs/Design/Polyte 12.3절).
namespace rocks::render {

namespace {

// section 하나가 만드는 항목 수(깊이, BasePass)다.
constexpr usize PolyteItemsPerSection = 2;

} // namespace

const char* RenderScene::PolyteOverrideViolation(uint32 flags, usize sectionCount,
                                                 Span<const RenderMaterialId> polyteMaterials,
                                                 const RenderMaterialTable& materials) noexcept {
    if (polyteMaterials.IsEmpty()) {
        return nullptr;
    }

    // 지형이 자기 머티리얼과 견주어 고르는 행이다(Docs/Design/Terrain 16.6절).
    if ((flags & RenderInstancePolyteOnly) != 0) {
        return "a Polyte-only instance has no Polyte override materials";
    }

    if (polyteMaterials.Size() != sectionCount) {
        return "Polyte override material count differs from the mesh section count";
    }

    for (const RenderMaterialId material : polyteMaterials) {
        if (!material.IsNull() && !materials.Contains(material)) {
            return "a Polyte override material id is not live";
        }
    }

    return nullptr;
}

Result<void> RenderScene::ReservePolyteOverrides(const SceneChangeList& changes) noexcept {
    for (const RenderInstanceAdd& add : changes.adds) {
        if (add.desc.polyteSectionMaterials.IsEmpty() || add.id.IsNull() ||
            add.id.slot.index >= rows_.Size()) {
            continue;
        }

        if (auto reserved =
                ReservePolyteOverride(add.id.slot.index, add.desc.polyteSectionMaterials.Size());
            !reserved) {
            return reserved;
        }
    }

    for (const RenderInstanceMeshUpdate& update : changes.meshUpdates) {
        if (update.polyteSectionMaterials.IsEmpty() || update.id.IsNull() ||
            update.id.slot.index >= rows_.Size()) {
            continue;
        }

        if (auto reserved =
                ReservePolyteOverride(update.id.slot.index, update.polyteSectionMaterials.Size());
            !reserved) {
            return reserved;
        }
    }

    // 배정은 대체가 없던 행에 목록을 만들 수 있다. section 목록의 용량은 이 packet에서 가장 긴
    // 목록에 맞춰 잡혀 있다.
    for (const RenderMaterialAssignment& assignment : changes.materialAssignments) {
        const uint32 row = assignment.instance.slot.index;
        if (assignment.polyteMaterial.IsNull() || assignment.instance.IsNull() ||
            row >= rows_.Size()) {
            continue;
        }

        if (auto reserved = ReservePolyteOverride(row, rows_[row].materials.Capacity());
            !reserved) {
            return reserved;
        }
    }

    return Result<void>::Success();
}

Result<void> RenderScene::ReservePolyteOverride(uint32 row, usize sectionCount) noexcept {
    UniquePtr<RowPolyteOverride>& polyteOverride = polyteOverrides_[row];
    if (polyteOverride == nullptr) {
        auto made = UniquePtr<RowPolyteOverride>::TryMake(*allocator_, *allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        polyteOverride = Move(made.Value());
    }

    if (auto grown = polyteOverride->materials.TryEnsureCapacity(sectionCount); !grown) {
        return grown;
    }

    return polyteOverride->items.TryEnsureCapacity(sectionCount * PolyteItemsPerSection);
}

void RenderScene::SetPolyteOverride(uint32 row, Span<const RenderMaterialId> polyteMaterials,
                                    RenderMaterialTable& materials) noexcept {
    RowPolyteOverride* const polyteOverride = polyteOverrides_[row].Get();
    if (polyteOverride == nullptr) {
        // Reserve가 만들지 않았으면 준 목록도 없다.
        return;
    }

    // 새 것의 사용자를 먼저 센다. 앞의 것과 같을 수 있다.
    bool hasAny = false;
    for (const RenderMaterialId material : polyteMaterials) {
        if (!material.IsNull()) {
            materials.AddUser(material);
            hasAny = true;
        }
    }

    for (const RenderMaterialId material : polyteOverride->materials) {
        if (!material.IsNull()) {
            materials.RemoveUser(material);
        }
    }

    polyteOverride->materials.Clear();
    if (hasAny) {
        (void)polyteOverride->materials.TryAppend(polyteMaterials);
    }

    // 항목은 옛 목록의 것이다.
    polyteOverride->items.Clear();
    rows_[row].appliesPolyteOverride = false;
}

bool RenderScene::AssignPolyteOverride(uint32 row, uint32 section, RenderMaterialId material,
                                       RenderMaterialTable& materials) noexcept {
    const Span<const RenderMaterialId> current = PolyteSectionMaterials(row);
    const RenderMaterialId old = current.IsEmpty() ? RenderMaterialId{} : current[section];
    if (old == material) {
        return false;
    }

    Array<RenderMaterialId>& overrides = polyteOverrides_[row]->materials;
    if (overrides.IsEmpty()) {
        (void)overrides.TryResize(rows_[row].materials.Size());
    }

    if (!material.IsNull()) {
        materials.AddUser(material);
    }

    if (!old.IsNull()) {
        materials.RemoveUser(old);
    }

    overrides[section] = material;
    for (const RenderMaterialId left : overrides) {
        if (!left.IsNull()) {
            return true;
        }
    }

    // 모든 칸이 null인 목록은 두지 않는다.
    overrides.Clear();
    return true;
}

bool RenderScene::AppliesPolyteOverride(uint32 row) const noexcept {
    constexpr uint32 Excluded = RenderInstanceNoPolyte | RenderInstancePolyteOnly;
    return polyteOverrideRules_.enabled && !PolyteSectionMaterials(row).IsEmpty() &&
           rows_[row].hasPolyteMesh && (flags_[row] & Excluded) == 0 &&
           (polyteOverrideRules_.allowSkinned || kind_[row] != RenderInstanceKind::SkinnedMesh);
}

bool RenderScene::RebuildPolyteItems(uint32 row, const RenderMaterialTable& materials,
                                     SectionMaterialSummary& summary) noexcept {
    RowPolyteOverride* const polyteOverride = polyteOverrides_[row].Get();
    if (polyteOverride == nullptr) {
        return false;
    }

    polyteOverride->items.Clear();
    if (!AppliesPolyteOverride(row)) {
        return false;
    }

    const RowSections& sections = rows_[row];
    const graphics::CullMode objectCull = ObjectCull(row);
    for (uint32 section = 0; section < sections.materials.Size(); ++section) {
        if (!sections.states[section].IsDrawn()) {
            continue;
        }

        const RenderMaterialId own = polyteOverride->materials[section];
        const bool isOverridden = !own.IsNull();
        const RenderMaterialId wanted = isOverridden ? own : sections.materials[section];
        const MeshSectionMaterial chosen = ChooseMeshSectionMaterial(materials, wanted, false);
        // 그릴 수 없는 Volume 머티리얼은 엔진 기본 머티리얼로 골라지므로, 고른 것이 아니라 준 것의
        // 영역을 본다.
        const RenderMaterial* const given = wanted.IsNull() ? nullptr : materials.Find(wanted);
        if (given != nullptr && given->traits.domain == MaterialDomain::Volume) {
            summary.polyteSupported = false;
            continue;
        }

        // 대체는 엔진 기본 머티리얼로 바꾸지 않는다. 원래 머티리얼로 그린 대체 메시가 있다.
        const bool isDrawn =
            chosen.choice == SectionMaterialChoice::Own ||
            (chosen.choice == SectionMaterialChoice::EngineDefault && !isOverridden);
        if (!isDrawn) {
            summary.polyteSupported = false;
            if (isOverridden) {
                ReportUnusablePolyteOverride(own, chosen);
            }

            continue;
        }

        const RenderMaterial& material = *chosen.material;
        summary.Add(material, evaluateWorldOffset_[row]);
        if (material::PolyteMaterialSupportOf(material.traits) ==
            material::PolyteMaterialSupport::Unsupported) {
            summary.polyteSupported = false;
            continue;
        }

        const graphics::CullMode cull =
            material.state.twoSided ? graphics::CullMode::None : objectCull;
        (void)polyteOverride->items.TryPushBack(
            DepthItem(material.traits, mesh_[row], cull, chosen.id, section));
        (void)polyteOverride->items.TryPushBack(
            BasePassItem(row, mesh_[row], section, material, chosen.id, cull));
    }

    return true;
}

void RenderScene::ReportUnusablePolyteOverride(RenderMaterialId material,
                                               const MeshSectionMaterial& chosen) noexcept {
    // 텍스처나 셰이더를 기다리는 동안은 알리지 않는다.
    if (chosen.verdict != RenderMaterialVerdict::Skip ||
        chosen.reason == RenderMaterialReason::Compiling) {
        return;
    }

    for (const RenderMaterialId reported : reportedPolyteOverrides_) {
        if (reported == material) {
            return;
        }
    }

    (void)reportedPolyteOverrides_.TryPushBack(material);
    Log::Warning(LogRenderer,
                 "Render material {Index}:{Generation} cannot be used as a Polyte override "
                 "material: {Reason}. Instances that use it are drawn with their fallback meshes "
                 "and original materials (reported once)",
                 material.slot.index, material.slot.generation,
                 RenderMaterialReasonName(chosen.reason));
}

} // namespace rocks::render
