#include <Renderer/RenderScene.h>

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Renderer/BasePassDrawState.h>
#include <Renderer/InstanceVisibility.h>
#include <Renderer/InstanceWorldMatrix.h>
#include <Renderer/MaterialVertexLayout.h>
#include <Renderer/RenderLightmapAtlasTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SplineMeshValues.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <TraceCapture/TraceCpuScope.h>

#include "RenderSceneItems.h"
#include "SectionMaterialSummary.h"

namespace rocks::render {

namespace {

// section 하나가 만드는 그리기 항목 상한이다(depth·velocity·base pass·그림자 depth·Wireframe —
// 42.5c절 RN6c, 편집 hit proxy — 49.4절 SP-RN2a, custom depth — 51.9.5절 PP6b).
constexpr usize DrawItemsPerSection = 7;
// 간접 메시의 section 하나가 만드는 항목 수(깊이, BasePass)다.
constexpr usize IndirectItemsPerSection = 2;

// 편집 Wireframe 항목(42.5c절 RN6c)이다: WPO section은 section 머티리얼과 그 컬(UE 원래 머티리얼
// 경로 — 정점 변형·마스크가 남는다), 나머지는 머티리얼 없음·컬 없음(UE WireframeMaterial)이다.
DrawItemKey WireframeItem(const material::MaterialShaderTraitsFixed& traits, RenderMeshId mesh,
                          graphics::CullMode cull, RenderMaterialId material,
                          uint32 section) noexcept {
    return WireframeMaterialNeeded(traits)
               ? DrawItemKey{MeshPass::Wireframe, mesh, cull, material, section}
               : DrawItemKey{MeshPass::Wireframe, mesh, graphics::CullMode::None, {}, section};
}

// 편집 hit proxy 항목(49.4절 SP-RN2a — UE TryAddMeshBatch)이다: 마스크·양면·WPO·PDO section은
// section 머티리얼과 그 컬, 나머지는 머티리얼 없이 물체 컬(UE 기본 머티리얼 대체 — 양면은 머티리얼
// 경로라 여기 오는 컬은 늘 물체 컬이다)이다.
DrawItemKey HitProxyItem(MeshPass pass, const material::MaterialShaderTraitsFixed& traits,
                         RenderMeshId mesh, graphics::CullMode cull, RenderMaterialId material,
                         uint32 section) noexcept {
    return HitProxyMaterialNeeded(traits) ? DrawItemKey{pass, mesh, cull, material, section}
                                          : DrawItemKey{pass, mesh, cull, {}, section};
}

// custom depth 항목(51.9.5절 PP6b)이다. 컬은 물체와 머티리얼의 것 그대로다.
DrawItemKey CustomDepthItem(const material::MaterialShaderTraitsFixed& traits, RenderMeshId mesh,
                            graphics::CullMode cull, RenderMaterialId material,
                            uint32 section) noexcept {
    return CustomDepthMaterialNeeded(traits)
               ? DrawItemKey{MeshPass::CustomDepth, mesh, cull, material, section}
               : DrawItemKey{MeshPass::CustomDepth, mesh, cull, {}, section};
}

// 배율 0의 WPO 끄기 거리²(cm²)다(0은 끄기 거리가 없다는 뜻이다).
constexpr double MinDisableDistanceSquared = 1e-6;

Box<double> WorldBoxOf(const BoxSphereBounds<double>& bounds) noexcept {
    return Box<double>(bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent);
}

// 바뀐 자리의 상자를 하나씩 구할 만한 갱신인가다. 더 많으면 묶음의 대부분이라 전체와 다르지 않다.
bool ListsFewSlots(const RenderInstanceGroupUpdate& update) noexcept {
    constexpr usize MaxListedSlots = 1024;
    return update.transformSlots.Size() + update.randomSlots.Size() + update.customSlots.Size() +
               update.emptied.Size() <=
           MaxListedSlots;
}

// 유한한 0 이상 거리인가다.
bool IsFiniteDistance(double value) noexcept {
    return math::IsFinite(value) && value >= 0.0;
}

// 호출자가 준 local bounds가 유한하고 크기가 음수가 아닌가다.
bool IsValidLocalBounds(const RenderLocalBounds& bounds) noexcept {
    return bounds.center.IsFinite() && bounds.extent.IsFinite() && bounds.extent.x >= 0.0 &&
           bounds.extent.y >= 0.0 && bounds.extent.z >= 0.0 &&
           IsFiniteDistance(bounds.sphereRadius);
}

bool Contains(Span<const RenderMaterialId> materials, RenderMaterialId wanted) noexcept {
    for (const RenderMaterialId material : materials) {
        if (material == wanted) {
            return true;
        }
    }

    return false;
}

// 아래 둘은 용량을 먼저 확보한 배열만 부른다(실패하지 않는다 — Reserve).
template <typename T>
void ResizeReserved(Array<T>& values, usize size) noexcept {
    (void)values.TryResize(size);
}

void PushReserved(Array<uint32>& values, uint32 value) noexcept {
    (void)values.TryPushBack(value);
}

// 천 갱신 하나가 쓰는 값 수다(위치 + 법선 — 38.5e절 RS12e).
usize ClothUpdateValueCount(const RenderClothUpdate& update) noexcept {
    usize count = 0;
    for (const RenderClothData& data : update.data) {
        count += data.positions.Size() + data.normals.Size();
    }

    return count;
}

bool IsClothBoneFinite(const RenderSkinBone& bone) noexcept {
    for (const auto& column : bone.columns) {
        for (const float value : column) {
            if (!math::IsFinite(value)) {
                return false;
            }
        }
    }

    return true;
}

bool AreClothVectorsFinite(Span<const Vec3> values) noexcept {
    for (const Vec3& value : values) {
        if (!value.IsFinite()) {
            return false;
        }
    }

    return true;
}

bool SameClothBone(const RenderSkinBone& left, const RenderSkinBone& right) noexcept {
    for (usize column = 0; column < 3; ++column) {
        for (usize component = 0; component < 4; ++component) {
            if (left.columns[column][component] != right.columns[column][component]) {
                return false;
            }
        }
    }

    return true;
}

// 두 벡터 열이 값까지 같은가다(천 갱신 바뀜 — 14.3절).
bool SameClothVectors(Span<const Vec3> left, Span<const Vec3> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].x != right[index].x || left[index].y != right[index].y ||
            left[index].z != right[index].z) {
            return false;
        }
    }

    return true;
}

// 섹션 상태 목록의 계약 위반 이유다(null이면 맞다 — 비었거나 섹션 수와 같고 아는 bit뿐이다).
const char* SectionStatesViolation(Span<const uint8> states, usize sectionCount) noexcept {
    if (states.IsEmpty()) {
        return nullptr;
    }

    if (states.Size() != sectionCount) {
        return "section state count differs from the mesh section count";
    }

    for (const uint8 state : states) {
        if ((state & ~uint32{RenderSectionStateMask}) != 0) {
            return "a section state has an unknown bit";
        }
    }

    return nullptr;
}

} // namespace

const char* RenderScene::MeshSectionsViolation(RenderInstanceKind kind, const RenderMesh* mesh,
                                               Span<const RenderMaterialId> sectionMaterials,
                                               Span<const uint8> sectionStates,
                                               const RenderMaterialTable& materials) noexcept {
    if (mesh == nullptr) {
        return "mesh id is not live";
    }

    // 종류와 메시가 맞아야 한다(38.5a절 RS12a — skinned는 skin 메시, 정적은 정적 메시).
    if ((kind == RenderInstanceKind::SkinnedMesh) != (mesh->boneCount != 0)) {
        return "instance kind does not match the mesh (skinned needs bones)";
    }

    if (sectionMaterials.Size() != mesh->sections.Size()) {
        return "section material count differs from the mesh section count";
    }

    for (const RenderMaterialId material : sectionMaterials) {
        if (!material.IsNull() && !materials.Contains(material)) {
            return "a section material id is not live";
        }
    }

    return SectionStatesViolation(sectionStates, sectionMaterials.Size());
}

namespace {

bool AreBonesFinite(Span<const RenderSkinBone> bones) noexcept {
    for (const RenderSkinBone& bone : bones) {
        if (!IsClothBoneFinite(bone)) {
            return false;
        }
    }

    return true;
}

// 메시의 morph 수와 같은 수의 유한한 가중치인가다(38.5c절 RS12c).
bool AreMorphWeightsValid(Span<const float> weights, uint32 morphTargetCount) noexcept {
    if (weights.Size() != morphTargetCount) {
        return false;
    }

    for (const float weight : weights) {
        if (!math::IsFinite(weight)) {
            return false;
        }
    }

    return true;
}

} // namespace

RenderScene::RenderScene(Allocator& allocator, RenderSceneId id) noexcept
    : allocator_(&allocator), id_(id), generation_(allocator), alive_(allocator), mesh_(allocator),
      localBounds_(allocator), localToWorld_(allocator), previousLocalToWorld_(allocator),
      actorWorldPosition_(allocator), flags_(allocator), hiddenFlags_(allocator),
      wireframeColor_(allocator), drawsBackFaces_(allocator), customDepth_(allocator),
      occlusionTest_(allocator), staticLighting_(allocator), unbuiltLightmap_(allocator),
      staticLightingFrame_(allocator), drawDistance_(allocator),
      distanceFieldSelfShadowBias_(allocator), evaluateWorldOffset_(allocator),
      worldOffsetWritesVelocity_(allocator), worldOffsetDisableDistance_(allocator),
      sortPriority_(allocator), sortDistanceOffset_(allocator), meshBounds_(allocator),
      worldBounds_(allocator), dirtyPending_(allocator), sectionsChanged_(allocator),
      negativeDeterminant_(allocator), dirtyFrame_(allocator), shapeFrame_(allocator),
      shadowShapeFrame_(allocator), shadowCacheBehavior_(allocator), materialRevision_(allocator),
      transformFrame_(allocator), teleportFrame_(allocator), rows_(allocator), rowLods_(allocator),
      instanceLods_(allocator), kind_(allocator), skins_(allocator), skinSlot_(allocator),
      freeSkinSlots_(allocator), cloths_(allocator), groups_(allocator),
      groupsMovedThis_(allocator), groupsMovedLast_(allocator), indirectRows_(allocator),
      polyteOverrides_(allocator), reportedPolyteOverrides_(allocator), splines_(allocator),
      splinesMovedThis_(allocator), splinesMovedLast_(allocator), customPrimitiveData_(allocator),
      customDataChangedThis_(allocator), customDataChangedLast_(allocator),
      keptMaterials_(allocator), keptStates_(allocator), clothScratchEntries_(allocator),
      clothScratchValues_(allocator), dirtyRows_(allocator), removedRows_(allocator),
      changedSectionRows_(allocator), movedThisFrame_(allocator), movedLastFrame_(allocator),
      particleDrawRows_(allocator), lights_(allocator), captures_(allocator), decals_(allocator),
      localFogVolumes_(allocator), heterogeneousVolumes_(allocator),
      virtualTextureVolumes_(allocator), virtualTextureRows_(allocator),
      virtualTexturePreloads_(allocator), meshPrepares_(allocator),
      parameterCollections_(allocator), terrains_(allocator), terrainVirtualTextures_(allocator),
      volumeLightmaps_(allocator), lightmapTexels_(allocator), idleMovables_(allocator) {
    terrains_.SetParameterCollections(&parameterCollections_);
}

Result<void> RenderScene::Reserve(const SceneChangeList& changes) noexcept {
    if (auto reserved = lights_.Reserve(changes); !reserved) {
        return reserved;
    }

    if (auto reserved = captures_.Reserve(changes); !reserved) {
        return reserved;
    }

    if (auto reserved = decals_.Reserve(changes); !reserved) {
        return reserved;
    }

    if (auto reserved = localFogVolumes_.Reserve(changes); !reserved) {
        return reserved;
    }

    if (auto reserved = heterogeneousVolumes_.Reserve(changes); !reserved) {
        return reserved;
    }

    if (auto reserved = virtualTextureVolumes_.Reserve(changes); !reserved) {
        return reserved;
    }

    if (auto reserved = parameterCollections_.Reserve(changes.parameterCollectionUpdates);
        !reserved) {
        return reserved;
    }

    if (auto reserved = terrains_.Reserve(changes); !reserved) {
        return reserved;
    }

    if (auto reserved = terrainVirtualTextures_.Reserve(changes, terrains_.RowCount()); !reserved) {
        return reserved;
    }

    if (auto reserved = volumeLightmaps_.Reserve(changes); !reserved) {
        return reserved;
    }

    if (auto reserved = lightmapTexels_.Reserve(changes); !reserved) {
        return reserved;
    }

    usize rows = alive_.Size();
    for (const RenderInstanceAdd& add : changes.adds) {
        // 상한을 넘는 index는 적용 때 계약 위반이다(행을 늘리지 않는다).
        if (!add.id.IsNull() && add.id.slot.index < RenderIdIndexLimit &&
            add.id.slot.index >= rows) {
            rows = static_cast<usize>(add.id.slot.index) + 1;
        }
    }

    // 실패하면 아무것도 바꾸지 않도록 모든 용량을 먼저 확보한다.
    Result<void> reserved = Result<void>::Success();
    const auto ensure = [&reserved](auto& values, usize capacity) noexcept {
        if (reserved) {
            reserved = values.TryEnsureCapacity(capacity);
        }
    };
    ensure(generation_, rows);
    ensure(alive_, rows);
    ensure(mesh_, rows);
    ensure(localBounds_, rows);
    ensure(localToWorld_, rows);
    ensure(previousLocalToWorld_, rows);
    ensure(actorWorldPosition_, rows);
    ensure(flags_, rows);
    ensure(hiddenFlags_, rows);
    ensure(wireframeColor_, rows);
    ensure(drawsBackFaces_, rows);
    ensure(customDepth_, rows);
    ensure(occlusionTest_, rows);
    ensure(staticLighting_, rows);
    ensure(unbuiltLightmap_, rows);
    ensure(staticLightingFrame_, rows);
    ensure(drawDistance_, rows);
    ensure(distanceFieldSelfShadowBias_, rows);
    ensure(evaluateWorldOffset_, rows);
    ensure(worldOffsetWritesVelocity_, rows);
    ensure(worldOffsetDisableDistance_, rows);
    ensure(sortPriority_, rows);
    ensure(sortDistanceOffset_, rows);
    ensure(meshBounds_, rows);
    ensure(worldBounds_, rows);
    ensure(dirtyPending_, rows);
    ensure(sectionsChanged_, rows);
    ensure(negativeDeterminant_, rows);
    ensure(dirtyFrame_, rows);
    ensure(shapeFrame_, rows);
    ensure(shadowShapeFrame_, rows);
    ensure(shadowCacheBehavior_, rows);
    ensure(materialRevision_, rows);
    ensure(transformFrame_, rows);
    ensure(teleportFrame_, rows);
    ensure(rows_, rows);
    ensure(kind_, rows);
    ensure(skins_, rows);
    ensure(skinSlot_, rows);
    ensure(freeSkinSlots_, rows);
    ensure(cloths_, rows);
    ensure(groups_, rows);
    ensure(groupsMovedThis_, rows);
    ensure(groupsMovedLast_, rows);
    ensure(indirectRows_, rows);
    ensure(polyteOverrides_, rows);
    ensure(splines_, rows);
    ensure(splinesMovedThis_, rows);
    ensure(splinesMovedLast_, rows);
    ensure(customPrimitiveData_, rows);
    ensure(customDataChangedThis_, rows);
    ensure(customDataChangedLast_, rows);
    ensure(dirtyRows_, rows);
    ensure(removedRows_, rows);
    ensure(changedSectionRows_, rows);
    ensure(movedThisFrame_, rows);
    ensure(movedLastFrame_, rows);
    if (!reserved) {
        return reserved;
    }

    ResizeReserved(generation_, rows);
    ResizeReserved(alive_, rows);
    ResizeReserved(mesh_, rows);
    ResizeReserved(localBounds_, rows);
    ResizeReserved(localToWorld_, rows);
    ResizeReserved(previousLocalToWorld_, rows);
    ResizeReserved(actorWorldPosition_, rows);
    ResizeReserved(flags_, rows);
    ResizeReserved(hiddenFlags_, rows);
    ResizeReserved(wireframeColor_, rows);
    ResizeReserved(drawsBackFaces_, rows);
    ResizeReserved(customDepth_, rows);
    ResizeReserved(occlusionTest_, rows);
    ResizeReserved(staticLighting_, rows);
    ResizeReserved(unbuiltLightmap_, rows);
    ResizeReserved(staticLightingFrame_, rows);
    ResizeReserved(drawDistance_, rows);
    ResizeReserved(distanceFieldSelfShadowBias_, rows);
    ResizeReserved(evaluateWorldOffset_, rows);
    ResizeReserved(worldOffsetWritesVelocity_, rows);
    ResizeReserved(worldOffsetDisableDistance_, rows);
    ResizeReserved(sortPriority_, rows);
    ResizeReserved(sortDistanceOffset_, rows);
    ResizeReserved(meshBounds_, rows);
    ResizeReserved(worldBounds_, rows);
    ResizeReserved(dirtyPending_, rows);
    ResizeReserved(sectionsChanged_, rows);
    ResizeReserved(negativeDeterminant_, rows);
    ResizeReserved(dirtyFrame_, rows);
    ResizeReserved(shapeFrame_, rows);
    ResizeReserved(shadowShapeFrame_, rows);
    ResizeReserved(shadowCacheBehavior_, rows);
    ResizeReserved(materialRevision_, rows);
    ResizeReserved(transformFrame_, rows);
    ResizeReserved(teleportFrame_, rows);
    ResizeReserved(kind_, rows);
    ResizeReserved(groups_, rows);
    ResizeReserved(indirectRows_, rows);
    ResizeReserved(polyteOverrides_, rows);
    ResizeReserved(splines_, rows);
    ResizeReserved(customPrimitiveData_, rows);
    while (skinSlot_.Size() < rows) {
        (void)skinSlot_.TryPushBack(NoSkinSlot);
    }
    while (rows_.Size() < rows) {
        (void)rows_.TryEmplaceBack(*allocator_);
    }

    while (skins_.Size() < rows) {
        (void)skins_.TryEmplaceBack(*allocator_);
    }

    while (cloths_.Size() < rows) {
        (void)cloths_.TryEmplaceBack(*allocator_);
    }

    // pose 복사 용량이다(38.5a절 RS12a — 적용은 실패하지 않는다).
    for (const RenderSkinPose& pose : changes.skinPoses) {
        if (pose.id.IsNull() || pose.id.slot.index >= rows) {
            continue;
        }

        RowSkin& skin = skins_[pose.id.slot.index];
        if (auto grown = skin.current.TryEnsureCapacity(pose.bones.Size()); !grown) {
            return grown;
        }

        // 받는 pose의 이전 pose는 지금 pose와 수가 같다.
        if (auto grown = skin.previous.TryEnsureCapacity(pose.bones.Size()); !grown) {
            return grown;
        }

        if (auto grown = skin.currentWeights.TryEnsureCapacity(pose.morphWeights.Size()); !grown) {
            return grown;
        }

        if (auto grown = skin.previousWeights.TryEnsureCapacity(pose.morphWeights.Size()); !grown) {
            return grown;
        }
    }

    if (auto grown = ReserveInstanceGroups(changes); !grown) {
        return grown;
    }

    if (auto grown = ReserveSplineMeshes(changes); !grown) {
        return grown;
    }

    if (auto grown = ReserveCustomPrimitiveData(changes); !grown) {
        return grown;
    }

    if (auto grown = virtualTextureRows_.Reserve(changes, rows); !grown) {
        return grown;
    }

    if (auto grown = instanceLods_.Reserve(changes, rows); !grown) {
        return grown;
    }

    if (auto grown = ReserveRowLods(changes, rows); !grown) {
        return grown;
    }

    // 천 결과 복사 용량이다(38.5e절 RS12e — 갱신은 행의 천 자료 전체를 바꾸므로 갱신 하나의 크기면
    // 된다).
    usize scratchEntries = 0;
    usize scratchValues = 0;
    for (const RenderClothUpdate& update : changes.clothUpdates) {
        if (update.id.IsNull() || update.id.slot.index >= rows) {
            continue;
        }

        RowCloth& cloth = cloths_[update.id.slot.index];
        const usize entries = update.data.Size();
        const usize values = ClothUpdateValueCount(update);
        scratchEntries = scratchEntries < entries ? entries : scratchEntries;
        scratchValues = scratchValues < values ? values : scratchValues;
        if (auto grown = cloth.current.TryEnsureCapacity(entries); !grown) {
            return grown;
        }

        if (auto grown = cloth.previous.TryEnsureCapacity(entries); !grown) {
            return grown;
        }

        if (auto grown = cloth.currentValues.TryEnsureCapacity(values); !grown) {
            return grown;
        }

        if (auto grown = cloth.previousValues.TryEnsureCapacity(values); !grown) {
            return grown;
        }
    }

    if (auto grown = clothScratchEntries_.TryEnsureCapacity(scratchEntries); !grown) {
        return grown;
    }

    if (auto grown = clothScratchValues_.TryEnsureCapacity(scratchValues); !grown) {
        return grown;
    }

    // 추가하거나 메시를 바꾸는 행의 section 목록 용량이다(빈 행만 늘어나는 것은 무해하다 — 적용은
    // 실패하지 않는다). 바꾸는 행은 앞의 목록을 옮겨 둘 자리도 있어야 한다. 같은 packet에서 여러 번
    // 바뀔 수 있어 가장 긴 목록으로 잡는다.
    usize keptSections = 0;
    const auto ensureSections = [this, &keptSections](RenderInstanceId id,
                                                      usize sections) noexcept -> Result<void> {
        if (id.IsNull() || id.slot.index >= rows_.Size()) {
            return Result<void>::Success();
        }

        RowSections& row = rows_[id.slot.index];
        keptSections = math::Max(keptSections, math::Max(row.materials.Size(), sections));
        if (auto grown = row.materials.TryEnsureCapacity(sections); !grown) {
            return grown;
        }

        if (auto grown = row.states.TryEnsureCapacity(sections); !grown) {
            return grown;
        }

        return row.items.TryEnsureCapacity(sections * DrawItemsPerSection);
    };
    for (const RenderInstanceAdd& add : changes.adds) {
        if (auto grown = ensureSections(add.id, add.desc.sectionMaterials.Size()); !grown) {
            return grown;
        }
    }

    for (const RenderInstanceMeshUpdate& update : changes.meshUpdates) {
        if (auto grown = ensureSections(update.id, update.sectionMaterials.Size()); !grown) {
            return grown;
        }
    }

    for (const RenderInstanceIndirectMesh& update : changes.indirectMeshes) {
        if (update.id.IsNull() || update.id.slot.index >= rows || update.mesh.IsNull()) {
            continue;
        }

        UniquePtr<RowIndirectMesh>& indirect = indirectRows_[update.id.slot.index];
        if (indirect == nullptr) {
            auto made = UniquePtr<RowIndirectMesh>::TryMake(*allocator_, *allocator_);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            indirect = Move(made.Value());
        }

        const usize sections = update.sectionMaterials.Size();
        if (auto grown = indirect->materials.TryEnsureCapacity(sections); !grown) {
            return grown;
        }

        if (auto grown = indirect->states.TryEnsureCapacity(sections); !grown) {
            return grown;
        }

        if (auto grown = indirect->items.TryEnsureCapacity(sections * IndirectItemsPerSection);
            !grown) {
            return grown;
        }
    }

    // section 목록의 용량을 읽으므로 위의 뒤다.
    if (auto grown = ReservePolyteOverrides(changes); !grown) {
        return grown;
    }

    if (auto grown = keptMaterials_.TryEnsureCapacity(keptSections); !grown) {
        return grown;
    }

    return keptStates_.TryEnsureCapacity(keptSections);
}

Result<void> RenderScene::ApplyInstanceChanges(const SceneChangeList& changes,
                                               RenderMeshTable& meshes,
                                               RenderMaterialTable& materials,
                                               uint64 frame) noexcept {
    ROCKS_TRACE_CPU_SCOPE("Renderer.InstanceChanges");
    if (frame <= lastFrame_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = Reserve(changes); !reserved) {
        return reserved;
    }

    lastFrame_ = frame;

    dirtyRows_.Clear();
    removedRows_.Clear();

    for (const RenderInstanceId id : changes.removes) {
        if (CheckLive(id, "remove")) {
            RemoveRow(id.slot.index, meshes, materials);
        }
    }

    for (const RenderInstanceAdd& add : changes.adds) {
        const RenderInstanceDesc& desc = add.desc;
        if (add.id.IsNull()) {
            Violation("add", add.id, "null instance id");
            continue;
        }

        const uint32 row = add.id.slot.index;
        if (row >= RenderIdIndexLimit) {
            Violation("add", add.id, "instance index exceeds RenderIdIndexLimit");
            continue;
        }

        if (alive_[row]) {
            Violation("add", add.id, "instance index is already live");
            continue;
        }

        if (add.id.slot.generation <= generation_[row]) {
            Violation("add", add.id, "generation is not newer than the removed instance");
            continue;
        }

        if (const char* reason = AddKindViolation(desc, meshes, materials); reason != nullptr) {
            Violation("add", add.id, reason);
            continue;
        }

        // 입자 물체는 메시와 section이 없다. 나머지는 AddKindViolation이 살아 있는 메시임을
        // 확인했다.
        const bool particles = desc.kind == RenderInstanceKind::Particles;
        const RenderMesh* const mesh = particles ? nullptr : meshes.Find(desc.mesh);
        if (const char* reason =
                StaticLightingViolation(desc.kind, mesh, desc.staticLighting, desc.unbuiltLightmap);
            reason != nullptr) {
            Violation("add", add.id, reason);
            continue;
        }

        if (const char* reason = VirtualTexturePrimitives::Violation(desc.virtualTexture);
            reason != nullptr) {
            Violation("add", add.id, reason);
            continue;
        }

        if (!desc.localToWorld.IsFinite() || !desc.actorWorldPosition.IsFinite() ||
            !IsFiniteDistance(desc.maxDrawDistance) || !IsFiniteDistance(desc.minDrawDistance) ||
            !IsFiniteDistance(desc.worldPositionOffsetDisableDistance) ||
            !IsFiniteDistance(static_cast<double>(desc.distanceFieldSelfShadowBias)) ||
            !math::IsFinite(desc.translucencySortDistanceOffset)) {
            Violation("add", add.id,
                      "transform or a distance is not finite, or a distance is "
                      "negative");
            continue;
        }

        generation_[row] = add.id.slot.generation;
        alive_[row] = true;
        mesh_[row] = desc.mesh;
        const bool spline = desc.kind == RenderInstanceKind::SplineMesh;
        localBounds_[row] = mesh == nullptr || spline ? desc.localBounds : mesh->bounds;
        localToWorld_[row] = desc.localToWorld;
        previousLocalToWorld_[row] = desc.localToWorld;
        actorWorldPosition_[row] = desc.actorWorldPosition;
        flags_[row] = virtualTextureRows_.Add(row, desc);
        wireframeColor_[row] = desc.wireframeColor;
        drawsBackFaces_[row] = desc.drawBackFaces;
        customDepth_[row] = desc.customDepth;
        occlusionTest_[row] = desc.occlusionTest;
        shadowCacheBehavior_[row] =
            particles ? RenderShadowCacheBehavior::Auto : desc.shadowCacheBehavior;
        SetStaticLighting(row, desc.staticLighting, desc.unbuiltLightmap);
        drawDistance_[row] = DrawDistanceRange{desc.minDrawDistance, desc.maxDrawDistance};
        distanceFieldSelfShadowBias_[row] = desc.distanceFieldSelfShadowBias;
        evaluateWorldOffset_[row] = desc.evaluateWorldPositionOffset;
        worldOffsetWritesVelocity_[row] = desc.worldPositionOffsetWritesVelocity;
        worldOffsetDisableDistance_[row] = desc.worldPositionOffsetDisableDistance;
        sortPriority_[row] = desc.translucencySortPriority;
        sortDistanceOffset_[row] = desc.translucencySortDistanceOffset;
        dirtyPending_[row] = false;
        transformFrame_[row] = 0;
        teleportFrame_[row] = 0;
        kind_[row] = desc.kind;
        ResetSkin(row);
        if (desc.kind == RenderInstanceKind::SkinnedMesh) {
            TakeSkinSlot(row);
        }

        ResetCloth(row);
        if (desc.kind == RenderInstanceKind::InstancedStaticMesh) {
            // 객체는 Reserve가 만들었다. 갱신이 오기 전에는 자리가 없다.
            groups_[row]->Reset();
        }

        if (spline) {
            // 새 인스턴스는 이 프레임에 갱신이 더 와도 이전 값이 없다(56.4절).
            *splines_[row] = RowSplineMesh{desc.splineMesh, desc.splineMesh, frame, frame};
        }

        // 자료가 있으면 앞 인스턴스의 값을 지운다(값이 있는 추가의 자료는 Reserve가 만들었다).
        if (RowCustomPrimitiveData* data = customPrimitiveData_[row].Get(); data != nullptr) {
            data->Reset(desc.customPrimitiveData, frame);
        }

        SetSections(row, mesh, desc.sectionMaterials, desc.sectionStates, materials);
        SetPolyteOverride(row, desc.polyteSectionMaterials, materials);
        if (!particles) {
            meshes.AddUser(desc.mesh);
        }

        ++liveCount_;
        UpdateWorldState(row);
        (void)RebuildDrawItems(row, materials);
        MarkShapeDirty(row, frame);
    }

    ApplyMeshUpdates(changes, meshes, materials, frame);
    ApplyIndirectMeshes(changes, meshes, materials);

    for (const RenderInstanceTransform& update : changes.transforms) {
        if (!CheckLive(update.id, "transform")) {
            continue;
        }

        if (!update.localToWorld.IsFinite() || !update.actorWorldPosition.IsFinite()) {
            Violation("transform", update.id, "transform is not finite");
            continue;
        }

        const uint32 row = update.id.slot.index;
        if (transformFrame_[row] != frame) {
            // 이 프레임 첫 갱신이다: 이전 = 프레임 시작의 현재.
            transformFrame_[row] = frame;
            previousLocalToWorld_[row] = localToWorld_[row];
            PushReserved(movedThisFrame_, row);
        }

        if (update.teleport) {
            teleportFrame_[row] = frame;
        }

        localToWorld_[row] = update.localToWorld;
        actorWorldPosition_[row] = update.actorWorldPosition;
        // teleport는 그 프레임 동안 유지한다(뒤 갱신도 이전 = 현재 — velocity 0).
        if (teleportFrame_[row] == frame) {
            previousLocalToWorld_[row] = update.localToWorld;
            if (IsSplineMesh(row)) {
                splines_[row]->previous = splines_[row]->current;
                splines_[row]->resetFrame = frame;
            }

            if (RowCustomPrimitiveData* data = customPrimitiveData_[row].Get(); data != nullptr) {
                data->DropMotion(frame);
            }
        }

        const bool wasNegative = negativeDeterminant_[row];
        UpdateWorldState(row);
        if (negativeDeterminant_[row] != wasNegative) {
            (void)RebuildDrawItems(row, materials);
            RebuildIndirectItems(row, materials);
        }

        MarkShapeDirty(row, frame, ShapeCause::Transform);
    }

    ApplyInstanceGroupUpdates(changes, frame);
    ApplySplineMeshUpdates(changes, materials, frame);
    ApplyCustomPrimitiveDataUpdates(changes, materials, frame);

    // Particles 행(53.13절)과 정점이 바뀌는 메시 행의 bounds(추가·변환 뒤)다.
    for (const RenderInstanceBoundsUpdate& update : changes.boundsUpdates) {
        if (!CheckLive(update.id, "bounds")) {
            continue;
        }

        const uint32 row = update.id.slot.index;
        const bool changesBounds = kind_[row] == RenderInstanceKind::Particles ||
                                   meshes.Find(mesh_[row])->hasDynamicVertices;
        if (!changesBounds || !IsValidLocalBounds(update.localBounds)) {
            Violation("bounds", update.id,
                      "the bounds of the instance are fixed or the new bounds are not finite");
            continue;
        }

        localBounds_[row] = update.localBounds;
        UpdateWorldState(row);
        MarkShapeDirty(row, frame);
    }

    // skinned pose(38.5a절 RS12a — 추가·변환 뒤)다. 이 프레임 첫 갱신이면 이전 = 직전 현재,
    // teleport면 이전 = 새 값(그 프레임 velocity 0)이다.
    for (const RenderSkinPose& pose : changes.skinPoses) {
        if (!CheckLive(pose.id, "skin pose")) {
            continue;
        }

        const uint32 row = pose.id.slot.index;
        const RenderMesh* mesh = meshes.Find(mesh_[row]);
        if (kind_[row] != RenderInstanceKind::SkinnedMesh || mesh == nullptr ||
            pose.bones.Size() != mesh->boneCount) {
            Violation("skin pose", pose.id,
                      "the instance is not skinned or the bone count differs from the mesh");
            continue;
        }

        if (!AreBonesFinite(pose.bones)) {
            Violation("skin pose", pose.id, "a bone matrix is not finite");
            continue;
        }

        if (!AreMorphWeightsValid(pose.morphWeights, mesh->morphTargetCount)) {
            Violation("skin pose", pose.id,
                      "the morph weight count differs from the mesh or a weight is not finite");
            continue;
        }

        RowSkin& skin = skins_[row];
        // 메시를 바꾼 프레임의 첫 pose는 이전 pose도 새 메시의 배치로 준다(53.14절).
        const bool hasPrevious =
            !pose.previousBones.IsEmpty() || !pose.previousMorphWeights.IsEmpty();
        if (hasPrevious && (skin.meshFrame != frame || skin.poseFrame == frame || pose.teleport)) {
            Violation("skin pose", pose.id,
                      "a previous pose is only accepted with the first pose after a mesh update "
                      "that does not teleport");
            continue;
        }

        if (hasPrevious &&
            (pose.previousBones.Size() != mesh->boneCount || !AreBonesFinite(pose.previousBones) ||
             !AreMorphWeightsValid(pose.previousMorphWeights, mesh->morphTargetCount))) {
            Violation("skin pose", pose.id,
                      "the previous pose does not fit the mesh or a value is not finite");
            continue;
        }

        if (hasPrevious) {
            skin.previous.Clear();
            (void)skin.previous.TryAppend(pose.previousBones);
            skin.previousWeights.Clear();
            (void)skin.previousWeights.TryAppend(pose.previousMorphWeights);
            skin.poseFrame = frame;
        } else if (skin.poseFrame != frame) {
            skin.previous.Clear();
            (void)skin.previous.TryAppend(skin.current.IsEmpty() ? pose.bones
                                                                 : skin.current.View());
            skin.previousWeights.Clear();
            (void)skin.previousWeights.TryAppend(
                skin.current.IsEmpty() ? pose.morphWeights : skin.currentWeights.View());
            skin.poseFrame = frame;
        }

        skin.current.Clear();
        (void)skin.current.TryAppend(pose.bones);
        skin.currentWeights.Clear();
        (void)skin.currentWeights.TryAppend(pose.morphWeights);
        if (pose.teleport) {
            skin.previous.Clear();
            (void)skin.previous.TryAppend(pose.bones);
            skin.previousWeights.Clear();
            (void)skin.previousWeights.TryAppend(pose.morphWeights);
        }

        MarkShapeDirty(row, frame, ShapeCause::Vertices);
    }

    // 천 결과(38.5e절 RS12e — skin pose 뒤)다. 갱신은 행의 천 자료 전체를 바꾼다(빈 자료는 끈다).
    for (const RenderClothUpdate& update : changes.clothUpdates) {
        if (!CheckLive(update.id, "cloth")) {
            continue;
        }

        if (const char* reason = ClothUpdateViolation(update, meshes); reason != nullptr) {
            Violation("cloth", update.id, reason);
            continue;
        }

        if (ApplyClothUpdate(update, frame)) {
            MarkShapeDirty(update.id.slot.index, frame, ShapeCause::Vertices);
            clothChangeFrame_ = frame;
        }
    }

    for (const RenderInstanceFlagsUpdate& update : changes.flagUpdates) {
        if (!CheckLive(update.id, "flags")) {
            continue;
        }

        const uint32 row = update.id.slot.index;
        const uint32 flags = virtualTextureRows_.SetFlags(row, update.flags);
        // Polyte의 셰이딩 bin은 그리기 상태를 담는다(Docs/Design/Polyte 6.2.1절).
        if (BasePassDrawStateOf(flags_[row]) != BasePassDrawStateOf(flags)) {
            MarkSectionsChanged(row);
        }

        // section 머티리얼을 고르는 셰이더나(지형 16.5절), 대체 머티리얼을 쓰는지가 바뀐다.
        constexpr uint32 OverrideFlags = RenderInstanceNoPolyte | RenderInstancePolyteForceMasked;
        const uint32 choiceFlags =
            RenderInstancePolyteOnly | (PolyteSectionMaterials(row).IsEmpty() ? 0u : OverrideFlags);
        const bool choiceChanged = ((flags_[row] ^ flags) & choiceFlags) != 0;
        flags_[row] = flags;
        if (choiceChanged) {
            (void)RebuildDrawItems(row, materials);
        }

        MarkShapeDirty(row, frame);
    }

    // 섹션 상태다(49.10절 SP-RN2d — 메시 편집기의 섹션 격리·강조).
    for (const RenderInstanceSectionStates& update : changes.sectionStateUpdates) {
        if (!CheckLive(update.id, "section states")) {
            continue;
        }

        const uint32 row = update.id.slot.index;
        RowSections& sections = rows_[row];
        if (const char* reason = SectionStatesViolation(update.states, sections.states.Size());
            reason != nullptr) {
            Violation("section states", update.id, reason);
            continue;
        }

        bool changed = false;
        bool hiddenChanged = false;
        for (usize section = 0; section < sections.states.Size(); ++section) {
            uint8& flags = sections.states[section].flags;
            const uint32 value = update.states.IsEmpty() ? 0u : uint32{update.states[section]};
            const uint32 difference = (flags ^ value) & RenderSectionStateMask;
            changed = changed || difference != 0;
            hiddenChanged = hiddenChanged || (difference & RenderSectionHidden) != 0;
            flags = static_cast<uint8>((flags & SectionMeshMask) | value);
        }

        // Polyte는 섹션 표에서 두 bit를 모두 읽는다.
        if (changed) {
            MarkSectionsChanged(row);
        }

        // 보통 메시의 외곽선 bit는 묶을 때 읽는다(그리기 항목·그림자 캐시는 그대로다).
        if (!hiddenChanged) {
            continue;
        }

        if (RebuildDrawItems(row, materials)) {
            MarkDirty(row, frame);
        }

        MarkRowShape(row, frame);
    }

    ApplyInstanceLods(changes, meshes, materials, frame);

    // 머티리얼 배정이다(23.4절 순서 8 — 인스턴스 제거·추가 뒤, 머티리얼 제거 앞).
    for (const RenderMaterialAssignment& assignment : changes.materialAssignments) {
        if (!CheckLive(assignment.instance, "material assignment")) {
            continue;
        }

        const uint32 row = assignment.instance.slot.index;
        RowSections& sections = rows_[row];
        if (assignment.section >= sections.materials.Size()) {
            Violation("material assignment", assignment.instance, "section index is out of range");
            continue;
        }

        if (!assignment.material.IsNull() && !materials.Contains(assignment.material)) {
            Violation("material assignment", assignment.instance, "material id is not live");
            continue;
        }

        // 대체는 한 칸이다. 목록의 규칙 가운데 수는 볼 것이 없다.
        if (!assignment.polyteMaterial.IsNull()) {
            const char* const reason = PolyteOverrideViolation(
                flags_[row], 1, Span<const RenderMaterialId>(&assignment.polyteMaterial, 1),
                materials);
            if (reason != nullptr) {
                Violation("material assignment", assignment.instance, reason);
                continue;
            }
        }

        const RenderMaterialId old = sections.materials[assignment.section];
        const bool overrideChanged =
            AssignPolyteOverride(row, assignment.section, assignment.polyteMaterial, materials);
        if (old == assignment.material && !overrideChanged) {
            continue;
        }

        if (!assignment.material.IsNull()) {
            materials.AddUser(assignment.material);
        }

        if (!old.IsNull()) {
            materials.RemoveUser(old);
        }

        sections.materials[assignment.section] = assignment.material;
        // GPU 항목은 최대 WPO 변위가 바뀔 때만 다시 올린다(53.5절).
        if (RebuildDrawItems(row, materials)) {
            MarkDirty(row, frame);
        }

        // 그리는 모양은 늘 바뀐다(masked·WPO 머티리얼 — 그림자 캐시 무효화).
        MarkRowShape(row, frame);
    }

    ApplyMeshPrepares(changes, meshes, materials);

    // 직전 프레임에 움직였고 이번에 갱신이 없는 행은 이전 = 현재로 바꾸고 다시 올린다(22.3절).
    for (const uint32 row : movedLastFrame_) {
        if (alive_[row] && transformFrame_[row] != frame &&
            !(previousLocalToWorld_[row] == localToWorld_[row])) {
            previousLocalToWorld_[row] = localToWorld_[row];
            MarkDirty(row, frame);
        }
    }

    SettleInstanceGroups(frame);
    SettleSplineMeshes(frame);
    SettleCustomPrimitiveData(frame);

    // 적용 밖에서 바뀐 행과, 배율이 바뀌었으면 WPO 끄기 거리가 있는 행(53.5절)과 거리로 자르는
    // 묶음(55.4절)이다. 그런 묶음은 배율을 곱한 묶음 값만 바뀐다. 인스턴스 항목은 그대로다.
    if (anyDirtyPending_ || viewDistanceScaleChanged_) {
        for (uint32 row = 0; row < alive_.Size(); ++row) {
            if (!alive_[row]) {
                continue;
            }

            if (dirtyPending_[row]) {
                MarkShapeDirty(row, frame);
            } else if (viewDistanceScaleChanged_ && worldOffsetDisableDistance_[row] > 0.0) {
                MarkShapeDirty(row, frame, ShapeCause::Vertices);
            } else if (const RenderInstanceGroup* group =
                           viewDistanceScaleChanged_ ? InstanceGroup(row) : nullptr;
                       group != nullptr && DependsOnViewDistance(group->Values())) {
                ListDirty(row, frame);
            }

            dirtyPending_[row] = false;
        }

        anyDirtyPending_ = false;
        viewDistanceScaleChanged_ = false;
    }

    movedLastFrame_.Clear();
    (void)movedLastFrame_.TryAppend(movedThisFrame_.View());
    movedThisFrame_.Clear();
    dirtyRows_.Sort();
    removedRows_.Sort();
    // 지운 묶음의 자료(자리 65536개면 3.4 MB)를 돌려준다.
    for (const uint32 row : removedRows_) {
        if (!alive_[row] || kind_[row] != RenderInstanceKind::InstancedStaticMesh) {
            groups_[row].Reset();
        }
    }

    ++applyCount_;
    return Result<void>::Success();
}

void RenderScene::ApplyMaterialChanges(const RenderMaterialTable& materials,
                                       bool applying) noexcept {
    // 판정 문맥이 바뀌면 모든 행이다(23.6절 — 머티리얼 없는 section의 Wait·MissingDefault).
    const bool all = materials.ContextChanged();
    const bool materialsChanged = !materials.Changed().IsEmpty() || all;
    // 대체 머티리얼의 규칙이 바뀌면 대체 목록이 있는 행이다(Docs/Design/Polyte 12.3.3절).
    const bool rulesChanged = polyteOverrideRulesChanged_;
    polyteOverrideRulesChanged_ = false;
    // 모양을 바꾸는 머티리얼이 읽지 않는 컬렉션이면 행을 훑지 않는다. 값은 프레임마다 바뀔 수 있다.
    const bool collectionsChanged =
        parameterCollections_.HasChanged() &&
        materials.AnyOf([this](const RenderMaterial& material) noexcept {
            return MaterialValuesShapeDepth(material.traits) &&
                   parameterCollections_.HasChanged(material);
        });
    if (!collectionsChanged) {
        parameterCollections_.ClearChanged();
    }

    if (!materialsChanged && !rulesChanged && !collectionsChanged) {
        return;
    }

    // Skip·머티리얼 없음 section은 엔진 기본 머티리얼을 쓴다(24.6절).
    const RenderMaterialChange defaultChange = ChangeOf(materials.EngineDefault(), materials);
    if (materialsChanged) {
        terrains_.MarkMaterialsChanged();
        terrainVirtualTextures_.MarkMaterialsChanged();
        TouchInstanceLods(materials, all || defaultChange == RenderMaterialChange::Structure);
    }

    const usize dirtyCount = dirtyRows_.Size();
    for (uint32 row = 0; row < alive_.Size(); ++row) {
        if (!alive_[row]) {
            continue;
        }

        if (const RowIndirectMesh* const indirect = indirectRows_[row].Get(); indirect != nullptr) {
            // 그릴 수 없는 section은 엔진 기본 머티리얼로 찍는다.
            bool isChanged = all || defaultChange == RenderMaterialChange::Structure;
            for (const RenderMaterialId material : indirect->materials) {
                isChanged =
                    isChanged || materials.ChangeOf(material) == RenderMaterialChange::Structure;
            }

            if (isChanged) {
                RebuildIndirectItems(row, materials);
            }
        }

        const Span<const RenderMaterialId> overrides = PolyteSectionMaterials(row);
        RenderMaterialChange change = all || (rulesChanged && !overrides.IsEmpty())
                                          ? RenderMaterialChange::Structure
                                          : ChangeOf(rows_[row], materials, defaultChange);
        for (const RowSections& lod : CoarserLods(row)) {
            const RenderMaterialChange coarser = ChangeOf(lod, materials, defaultChange);
            change = coarser > change ? coarser : change;
        }

        for (usize section = 0; rows_[row].appliesPolyteOverride && section < overrides.Size();
             ++section) {
            const RenderMaterialChange own = ChangeOf(overrides[section], materials);
            change = own > change ? own : change;
        }

        if (change == RenderMaterialChange::None) {
            continue;
        }

        ++materialRevision_[row];
        if (change != RenderMaterialChange::Structure || !RebuildDrawItems(row, materials)) {
            continue;
        }

        // 켜진 WPO나 최대 변위가 바뀌었다(53.5절). GPU Scene 항목을 다시 올린다.
        if (applying) {
            MarkShapeDirty(row, lastFrame_);
        } else {
            dirtyPending_[row] = true;
            anyDirtyPending_ = true;
        }
    }

    if (dirtyRows_.Size() != dirtyCount) {
        dirtyRows_.Sort();
    }

    parameterCollections_.ClearChanged();
}

void RenderScene::ApplyTerrains(const SceneChangeList& changes, RenderMaterialTable& materials,
                                GpuScene& gpuScene) noexcept {
    terrains_.Apply(changes, materials, gpuScene);
    terrainVirtualTextures_.Apply(changes, terrains_);
}

bool RenderScene::UpdateVirtualTexturePrimitives(bool enabled, bool shown) noexcept {
    bool changed =
        terrainVirtualTextures_.UpdateMainPass(virtualTextureVolumes_, enabled, shown, terrains_);
    if (!virtualTextureRows_.Update(virtualTextureVolumes_, enabled, shown)) {
        return changed;
    }

    const usize dirtyCount = dirtyRows_.Size();
    for (const uint32 row : virtualTextureRows_.Rows()) {
        const uint32 flags = virtualTextureRows_.EffectiveFlags(row);
        const double farthest = virtualTextureRows_.EffectiveMaxDrawDistance(row);
        if (flags == flags_[row] && farthest == drawDistance_[row].maximum) {
            continue;
        }

        // 플래그 갱신과 같이 Polyte의 셰이딩 bin을 다시 정한다.
        if (BasePassDrawStateOf(flags_[row]) != BasePassDrawStateOf(flags)) {
            MarkSectionsChanged(row);
        }

        flags_[row] = flags;
        drawDistance_[row].maximum = farthest;
        MarkShapeDirty(row, lastFrame_);
        changed = true;
    }

    if (dirtyRows_.Size() != dirtyCount) {
        dirtyRows_.Sort();
    }

    return changed;
}

void RenderScene::Clear(RenderMeshTable& meshes, RenderMaterialTable& materials) noexcept {
    // 제거 행 목록은 행 수만큼 용량이 있다(Reserve) — 행마다 한 번이다.
    removedRows_.Clear();
    for (uint32 row = 0; row < alive_.Size(); ++row) {
        if (alive_[row]) {
            RemoveRow(row, meshes, materials);
        }
    }

    // 지형 component도 머티리얼 사용자를 잡았다(45.2.3절 TNR1 — 같은 장면 제거의 머티리얼 제거가
    // Busy가 되지 않게 놓는다).
    terrains_.Clear(materials);
    terrainVirtualTextures_.Clear();
    for (UniquePtr<RenderInstanceGroup>& group : groups_) {
        group.Reset();
    }

    groupsMovedThis_.Clear();
    groupsMovedLast_.Clear();
    for (UniquePtr<RowIndirectMesh>& indirect : indirectRows_) {
        indirect.Reset();
    }

    for (UniquePtr<RowPolyteOverride>& polyteOverride : polyteOverrides_) {
        polyteOverride.Reset();
    }

    reportedPolyteOverrides_.Clear();
    for (UniquePtr<RowSplineMesh>& spline : splines_) {
        spline.Reset();
    }

    splinesMovedThis_.Clear();
    splinesMovedLast_.Clear();
    for (UniquePtr<RowCustomPrimitiveData>& data : customPrimitiveData_) {
        data.Reset();
    }

    customDataChangedThis_.Clear();
    customDataChangedLast_.Clear();
    virtualTextureRows_.Clear();
    virtualTexturePreloads_.Clear();
    dirtyRows_.Clear();
    movedThisFrame_.Clear();
    movedLastFrame_.Clear();
}

bool RenderScene::IsAlive(RenderInstanceId id) const noexcept {
    return !id.IsNull() && id.slot.index < alive_.Size() && alive_[id.slot.index] &&
           generation_[id.slot.index] == id.slot.generation;
}

bool RenderScene::IsSkinMoving(uint32 row) const noexcept {
    if (kind_[row] != RenderInstanceKind::SkinnedMesh) {
        return false;
    }

    // 천 결과는 pose와 따로 온다(38.5e절 RS12e).
    for (uint32 slot = 0; slot < ClothSlotCount(row); ++slot) {
        if (IsClothSlotMoving(row, slot, lastFrame_)) {
            return true;
        }
    }

    const RowSkin& skin = skins_[row];
    if (skin.poseFrame != lastFrame_ || skin.previous.Size() != skin.current.Size() ||
        skin.previousWeights.Size() != skin.currentWeights.Size()) {
        return false;
    }

    for (usize index = 0; index < skin.currentWeights.Size(); ++index) {
        if (skin.currentWeights[index] != skin.previousWeights[index]) {
            return true;
        }
    }

    for (usize bone = 0; bone < skin.current.Size(); ++bone) {
        if (!SameClothBone(skin.current[bone], skin.previous[bone])) {
            return true;
        }
    }

    return false;
}

uint32 RenderScene::FindClothSlot(uint32 row, uint32 dataIndex) const noexcept {
    const RowCloth& cloth = cloths_[row];
    for (usize slot = 0; slot < cloth.current.Size(); ++slot) {
        if (cloth.current[slot].dataIndex == dataIndex) {
            return static_cast<uint32>(slot);
        }
    }

    return RenderNoClothSlot;
}

RenderClothSlot RenderScene::ClothSlot(uint32 row, uint32 slot) const noexcept {
    const RowCloth& cloth = cloths_[row];
    const ClothEntry& entry = cloth.current[slot];
    const Span<const Vec3> values = cloth.currentValues.View();
    return RenderClothSlot{entry.dataIndex, values.Slice(entry.start, entry.count),
                           values.Slice(entry.start + entry.count, entry.count),
                           entry.clothToLocal};
}

RenderClothSlot RenderScene::PreviousClothSlot(uint32 row, uint32 slot,
                                               uint64 frame) const noexcept {
    const RowCloth& cloth = cloths_[row];
    if (cloth.updateFrame != frame) {
        return ClothSlot(row, slot);
    }

    const ClothEntry& entry = cloth.previous[slot];
    const Span<const Vec3> values = cloth.previousValues.View();
    return RenderClothSlot{entry.dataIndex, values.Slice(entry.start, entry.count),
                           values.Slice(entry.start + entry.count, entry.count),
                           entry.clothToLocal};
}

bool RenderScene::IsClothSlotMoving(uint32 row, uint32 slot, uint64 frame) const noexcept {
    const RowCloth& cloth = cloths_[row];
    return cloth.updateFrame == frame && cloth.current[slot].moving;
}

const char* RenderScene::ClothUpdateViolation(const RenderClothUpdate& update,
                                              const RenderMeshTable& meshes) const noexcept {
    const uint32 row = update.id.slot.index;
    const RenderMesh* mesh = meshes.Find(mesh_[row]);
    if (kind_[row] != RenderInstanceKind::SkinnedMesh || mesh == nullptr ||
        mesh->clothSections.IsEmpty()) {
        return "the instance is not skinned or its mesh has no cloth sections";
    }

    if (!math::IsFinite(update.blendWeight) || !update.worldScale.IsFinite()) {
        return "the blend weight or world scale is not finite";
    }

    for (usize index = 0; index < update.data.Size(); ++index) {
        const RenderClothData& data = update.data[index];
        const RenderMeshClothSection* section = nullptr;
        for (const RenderMeshClothSection& candidate : mesh->clothSections) {
            if (candidate.dataIndex == data.dataIndex) {
                section = &candidate;
            }
        }

        if (section == nullptr) {
            return "a cloth data index is not a cloth section of the mesh";
        }

        for (usize other = 0; other < index; ++other) {
            if (update.data[other].dataIndex == data.dataIndex) {
                return "a cloth data index appears twice";
            }
        }

        if (data.positions.Size() != data.normals.Size() ||
            data.positions.Size() < section->requiredSimVertices) {
            return "cloth positions and normals differ in size or are fewer than the mapping needs";
        }

        if (!AreClothVectorsFinite(data.positions) || !AreClothVectorsFinite(data.normals) ||
            !IsClothBoneFinite(data.clothToLocal)) {
            return "a cloth position, normal or transform is not finite";
        }
    }

    return nullptr;
}

bool RenderScene::ApplyClothUpdate(const RenderClothUpdate& update, uint64 frame) noexcept {
    RowCloth& cloth = cloths_[update.id.slot.index];
    // 직전 현재와 비교한 바뀜이다(구성·값·행렬·섞기 무게·world scale — 천 14.3절). 같은 값을 다시
    // 보낸 갱신은 ShapeFrame을 올리지 않는다(CX8c가 매 packet 보낸다).
    bool changed = cloth.current.Size() != update.data.Size() ||
                   cloth.blendWeight != update.blendWeight ||
                   !SameClothVectors(Span<const Vec3>(&cloth.worldScale, 1),
                                     Span<const Vec3>(&update.worldScale, 1));
    for (usize index = 0; index < update.data.Size() && !changed; ++index) {
        const ClothEntry& old = cloth.current[index];
        const RenderClothData& data = update.data[index];
        const Span<const Vec3> values = cloth.currentValues.View();
        changed = old.dataIndex != data.dataIndex || old.count != data.positions.Size() ||
                  !SameClothBone(old.clothToLocal, data.clothToLocal) ||
                  !SameClothVectors(values.Slice(old.start, old.count), data.positions) ||
                  !SameClothVectors(values.Slice(old.start + old.count, old.count), data.normals);
    }

    // 이전 값의 출처다: 이 프레임 첫 갱신이면 직전 현재, 두 번째부터는 이미 정한 이전(프레임 시작
    // 값)이다. 출처에 없는 dataIndex와 teleport는 새 값이다. teleport는 그 프레임 동안 유지한다.
    if (update.teleport) {
        cloth.teleportFrame = frame;
    }

    const bool teleport = cloth.teleportFrame == frame;
    const bool sameFrame = cloth.updateFrame == frame;
    const Span<const ClothEntry> sourceEntries =
        sameFrame ? cloth.previous.View() : cloth.current.View();
    const Span<const Vec3> sourceValues =
        sameFrame ? cloth.previousValues.View() : cloth.currentValues.View();
    clothScratchEntries_.Clear();
    clothScratchValues_.Clear();
    for (const RenderClothData& data : update.data) {
        const ClothEntry* source = nullptr;
        if (!teleport) {
            for (const ClothEntry& entry : sourceEntries) {
                if (entry.dataIndex == data.dataIndex && entry.count == data.positions.Size()) {
                    source = &entry;
                }
            }
        }

        ClothEntry previous;
        previous.dataIndex = data.dataIndex;
        previous.start = clothScratchValues_.Size();
        previous.count = data.positions.Size();
        if (source != nullptr) {
            previous.clothToLocal = source->clothToLocal;
            (void)clothScratchValues_.TryAppend(
                sourceValues.Slice(source->start, 2 * source->count));
        } else {
            previous.clothToLocal = data.clothToLocal;
            (void)clothScratchValues_.TryAppend(data.positions);
            (void)clothScratchValues_.TryAppend(data.normals);
        }

        (void)clothScratchEntries_.TryPushBack(previous);
    }

    cloth.previous.Clear();
    (void)cloth.previous.TryAppend(clothScratchEntries_.View());
    cloth.previousValues.Clear();
    (void)cloth.previousValues.TryAppend(clothScratchValues_.View());
    cloth.current.Clear();
    cloth.currentValues.Clear();
    for (usize index = 0; index < update.data.Size(); ++index) {
        const RenderClothData& data = update.data[index];
        ClothEntry current;
        current.dataIndex = data.dataIndex;
        current.start = cloth.currentValues.Size();
        current.count = data.positions.Size();
        current.clothToLocal = data.clothToLocal;
        (void)cloth.currentValues.TryAppend(data.positions);
        (void)cloth.currentValues.TryAppend(data.normals);
        const ClothEntry& previous = cloth.previous[index];
        bool moving = !SameClothBone(current.clothToLocal, previous.clothToLocal);
        for (usize value = 0; value < 2 * current.count && !moving; ++value) {
            const Vec3& now = cloth.currentValues[current.start + value];
            const Vec3& before = cloth.previousValues[previous.start + value];
            moving = now.x != before.x || now.y != before.y || now.z != before.z;
        }

        current.moving = moving;
        (void)cloth.current.TryPushBack(current);
    }

    cloth.blendWeight = update.blendWeight;
    cloth.worldScale = update.worldScale;
    cloth.updateFrame = frame;
    return changed;
}

Result<void> RenderScene::ReserveInstanceGroups(const SceneChangeList& changes) noexcept {
    for (const RenderInstanceAdd& add : changes.adds) {
        const uint32 row = add.id.slot.index;
        if (add.desc.kind != RenderInstanceKind::InstancedStaticMesh || add.id.IsNull() ||
            row >= groups_.Size() || groups_[row]) {
            continue;
        }

        auto created = UniquePtr<RenderInstanceGroup>::TryMake(*allocator_, *allocator_);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        groups_[row] = Move(created.Value());
    }

    for (const RenderInstanceGroupUpdate& update : changes.instanceGroupUpdates) {
        const uint32 row = update.id.slot.index;
        if (update.id.IsNull() || row >= groups_.Size() || !groups_[row]) {
            continue;
        }

        if (auto reserved = groups_[row]->Reserve(update); !reserved) {
            return reserved;
        }
    }

    return Result<void>::Success();
}

Box<double> RenderScene::InstanceGroupUpdateBox(uint32 row, const RenderInstanceGroupUpdate& update,
                                                bool whole) const noexcept {
    const RenderInstanceGroup& group = *groups_[row];
    if (whole) {
        return group.LiveCount() == 0 ? Box<double>::Empty() : WorldBoxOf(worldBounds_[row]);
    }

    const RenderLocalBounds& mesh = localBounds_[row];
    const BoxSphereBounds<double> local{mesh.center, mesh.extent, mesh.sphereRadius};
    Box<double> box = Box<double>::Empty();
    const Span<const uint32> lists[] = {update.transformSlots, update.randomSlots,
                                        update.customSlots, update.emptied};
    for (const Span<const uint32> slots : lists) {
        for (const uint32 slot : slots) {
            if (group.IsOccupied(slot)) {
                box = box.Union(WorldBoxOf(TransformBoxSphereBounds(
                    local, InstanceWorldMatrix(group.Local(slot), localToWorld_[row]))));
            }
        }
    }

    const double pad = rows_[row].worldOffsetExtent;
    return box.IsEmpty() ? box : box.ExpandedBy(Vec3d::Splat(pad));
}

void RenderScene::ApplyInstanceGroupUpdates(const SceneChangeList& changes, uint64 frame) noexcept {
    for (const RenderInstanceGroupUpdate& update : changes.instanceGroupUpdates) {
        if (!CheckLive(update.id, "instance group update")) {
            continue;
        }

        const uint32 row = update.id.slot.index;
        if (kind_[row] != RenderInstanceKind::InstancedStaticMesh) {
            Violation("instance group update", update.id, "the instance is not a group");
            continue;
        }

        RenderInstanceGroup& group = *groups_[row];
        if (const char* reason = group.Violation(update, frame); reason != nullptr) {
            Violation("instance group update", update.id, reason);
            continue;
        }

        // 가상 텍스처는 바뀐 자리의 옛 상자와 새 상자만 다시 그린다(VirtualTexture 8.3절).
        const bool painted = virtualTextureRows_.Find(row) != nullptr;
        const bool whole = static_cast<bool>(update.all) ||
                           update.values.customDataCount != group.Values().customDataCount ||
                           !ListsFewSlots(update);
        if (painted) {
            virtualTextureRows_.DamagePart(row, InstanceGroupUpdateBox(row, update, whole));
        }

        const RenderInstanceGroup::Changes changed = group.Apply(update, frame);
        UpdateWorldState(row);
        if (painted) {
            virtualTextureRows_.DamagePart(row, InstanceGroupUpdateBox(row, update, whole));
        }

        const bool usesInputs = changed.materialInputs && DepthUsesMaterial(row);
        if (changed.shape || usesInputs) {
            shapeFrame_[row] = frame;
            // 자리를 옮기기만 한 것은 변환이 달라진 것과 같다.
            if (changed.members || usesInputs || ShadowSees(row, ShapeCause::Transform)) {
                shadowShapeFrame_[row] = frame;
            }
        }

        if (group.HasMoving()) {
            PushReserved(groupsMovedThis_, row);
        }

        ListDirty(row, frame);
    }
}

void RenderScene::SettleInstanceGroups(uint64 frame) noexcept {
    // 직전 프레임에 움직였고 이번에 갱신이 없는 묶음은 이전 = 현재로 바꾸고 다시 올린다. 갱신이 온
    // 묶음은 Apply가 이미 이전 행렬을 바꿨다.
    for (const uint32 row : groupsMovedLast_) {
        if (InstanceGroup(row) != nullptr && !groups_[row]->HasUpdate(frame) &&
            groups_[row]->HasMoving()) {
            groups_[row]->Settle(frame);
            ListDirty(row, frame);
        }
    }

    groupsMovedLast_.Clear();
    (void)groupsMovedLast_.TryAppend(groupsMovedThis_.View());
    groupsMovedThis_.Clear();
}

Result<void> RenderScene::ReserveSplineMeshes(const SceneChangeList& changes) noexcept {
    for (const RenderInstanceAdd& add : changes.adds) {
        const uint32 row = add.id.slot.index;
        if (add.desc.kind != RenderInstanceKind::SplineMesh || add.id.IsNull() ||
            row >= splines_.Size() || splines_[row]) {
            continue;
        }

        auto created = UniquePtr<RowSplineMesh>::TryMake(*allocator_);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        splines_[row] = Move(created.Value());
    }

    return Result<void>::Success();
}

void RenderScene::ApplySplineMeshUpdates(const SceneChangeList& changes,
                                         const RenderMaterialTable& materials,
                                         uint64 frame) noexcept {
    for (const RenderSplineMeshUpdate& update : changes.splineMeshUpdates) {
        if (!CheckLive(update.id, "spline mesh update")) {
            continue;
        }

        const uint32 row = update.id.slot.index;
        if (!IsSplineMesh(row)) {
            Violation("spline mesh update", update.id, "the instance is not a spline mesh");
            continue;
        }

        if (!IsFiniteSplineMesh(update.splineMesh) || !IsValidLocalBounds(update.localBounds)) {
            Violation("spline mesh update", update.id, "the curve or its bounds are not finite");
            continue;
        }

        RowSplineMesh& spline = *splines_[row];
        const bool wasMirrored = IsSplineMeshStartMirrored(spline.current);
        if (spline.updateFrame != frame) {
            spline.updateFrame = frame;
            spline.previous = spline.current;
            PushReserved(splinesMovedThis_, row);
        }

        spline.current = update.splineMesh;
        if (spline.resetFrame == frame) {
            spline.previous = spline.current;
        }

        localBounds_[row] = update.localBounds;
        UpdateWorldState(row);
        if (IsSplineMeshStartMirrored(spline.current) != wasMirrored) {
            (void)RebuildDrawItems(row, materials);
        }

        MarkShapeDirty(row, frame);
    }
}

void RenderScene::SettleSplineMeshes(uint64 frame) noexcept {
    for (const uint32 row : splinesMovedLast_) {
        if (IsSplineMeshMoving(row) && splines_[row]->updateFrame != frame) {
            splines_[row]->previous = splines_[row]->current;
            MarkDirty(row, frame);
        }
    }

    splinesMovedLast_.Clear();
    (void)splinesMovedLast_.TryAppend(splinesMovedThis_.View());
    splinesMovedThis_.Clear();
}

bool RenderScene::DepthUsesMaterial(uint32 row) const noexcept {
    for (uint32 order = 0; order < DrawLodCount(row); ++order) {
        for (const DrawItemKey& item : LodDrawItems(row, order)) {
            if (item.pass == MeshPass::ShadowMaterial || item.pass == MeshPass::MaterialDepth ||
                item.pass == MeshPass::Translucent) {
                return true;
            }
        }
    }

    // Polyte로 그리는 그림자는 대체 머티리얼의 마스크를 쓴다.
    if (UsesPolyteOverride(row)) {
        for (const DrawItemKey& item : PolyteDrawItems(row)) {
            if (item.pass == MeshPass::MaterialDepth) {
                return true;
            }
        }
    }

    return false;
}

bool RenderScene::SelectsInstanceLods(uint32 row) const noexcept {
    const RenderInstanceGroup* const group = InstanceGroup(row);
    if (group == nullptr || CoarserLods(row).IsEmpty() ||
        group->Values().lodSelection == RenderInstanceLodSelection::Fixed) {
        return false;
    }

    // 섹션 번호는 LOD마다 뜻이 다르다(55.6절).
    for (const SectionState& state : rows_[row].states) {
        if ((state.flags & RenderSectionStateMask) != 0) {
            return false;
        }
    }

    return true;
}

Result<void> RenderScene::ReserveRowLods(const SceneChangeList& changes, usize rowCount) noexcept {
    for (const RenderInstanceLods& update : changes.instanceLods) {
        const uint32 row = update.id.slot.index;
        if (update.lods.Size() < 2 || update.lods.Size() > RenderMaxInstanceLods ||
            update.id.IsNull() || row >= rowCount || !groups_[row]) {
            continue;
        }

        if (rowLods_.Size() < rowCount) {
            if (auto grown = rowLods_.TryResize(rowCount); !grown) {
                return grown;
            }
        }

        if (!rowLods_[row]) {
            auto created = UniquePtr<RowLods>::TryMake(*allocator_, *allocator_);
            if (!created) {
                return Result<void>::Failure(created.Error());
            }

            rowLods_[row] = Move(created.Value());
        }

        Array<RowSections>& lods = rowLods_[row]->lods;
        for (usize index = 0; index + 1 < update.lods.Size(); ++index) {
            if (index == lods.Size()) {
                if (auto grown = lods.TryEmplaceBack(*allocator_); !grown) {
                    return Result<void>::Failure(grown.Error());
                }
            }

            const usize sections = update.lods[index + 1].sectionMaterials.Size();
            Result<void> grown = lods[index].materials.TryEnsureCapacity(sections);
            if (grown) {
                grown = lods[index].states.TryEnsureCapacity(sections);
            }

            if (grown) {
                grown = lods[index].items.TryEnsureCapacity(sections * DrawItemsPerSection);
            }

            if (!grown) {
                return grown;
            }
        }
    }

    return Result<void>::Success();
}

void RenderScene::ResetRowLods(uint32 row, const RenderMeshTable& meshes) noexcept {
    if (row >= rowLods_.Size() || !rowLods_[row]) {
        return;
    }

    for (RowSections& sections : CoarserLods(row)) {
        DropSectionCounts(sections);
        sections.materials.Clear();
        sections.states.Clear();
        sections.items.Clear();
    }

    RowLods& held = *rowLods_[row];
    held.count = 0;
    const Span<const SceneInstanceLod> lods = instanceLods_.Lods(row);
    if (InstanceGroup(row) == nullptr || lods.Size() < 2 || lods[0].mesh != mesh_[row]) {
        return;
    }

    held.count = static_cast<uint32>(lods.Size() - 1);
    for (usize index = 0; index < held.count; ++index) {
        const SceneInstanceLod& lod = lods[index + 1];
        // 사용자를 센 메시라 살아 있다.
        const RenderMesh& mesh = *meshes.Find(lod.mesh);
        RowSections& sections = held.lods[index];
        (void)sections.materials.TryAppend(instanceLods_.Materials(row, lod));
        for (usize section = 0; section < mesh.sections.Size(); ++section) {
            SectionState state{RenderMaterialVerdict::Draw, RenderMaterialReason::None};
            state.flags = SectionFlagsOf(mesh, {}, section);
            (void)sections.states.TryPushBack(state);
        }
    }
}

void RenderScene::ResetCloth(uint32 row) noexcept {
    RowCloth& cloth = cloths_[row];
    cloth.current.Clear();
    cloth.currentValues.Clear();
    cloth.previous.Clear();
    cloth.previousValues.Clear();
    cloth.blendWeight = 1.0f;
    cloth.worldScale = Vec3(1.0f, 1.0f, 1.0f);
    cloth.updateFrame = 0;
    cloth.teleportFrame = 0;
}

bool RenderScene::CheckLive(RenderInstanceId id, const char* command) noexcept {
    if (IsAlive(id)) {
        return true;
    }

    Violation(command, id, "instance id is not live (stale generation or never added)");
    return false;
}

void RenderScene::Violation(const char* command, RenderInstanceId id, const char* reason) noexcept {
    ++contractViolations_;
    Log::Error(LogRenderer,
               "Render scene {Command} ignored for instance {Index}:{Generation}: {Reason}",
               command, id.slot.index, id.slot.generation, reason);
}

void RenderScene::MarkDirty(uint32 row, uint64 frame) noexcept {
    if (kind_[row] == RenderInstanceKind::InstancedStaticMesh) {
        groups_[row]->MarkAllChanged(frame);
    }

    ListDirty(row, frame);
}

void RenderScene::ListDirty(uint32 row, uint64 frame) noexcept {
    if (dirtyFrame_[row] != frame) {
        dirtyFrame_[row] = frame;
        PushReserved(dirtyRows_, row);
    }
}

bool RenderScene::ShadowSees(uint32 row, ShapeCause cause) const noexcept {
    switch (shadowCacheBehavior_[row]) {
    case RenderShadowCacheBehavior::Rigid:
        return cause != ShapeCause::Vertices;

    case RenderShadowCacheBehavior::Static:
        return cause == ShapeCause::Other;

    case RenderShadowCacheBehavior::Auto:
    case RenderShadowCacheBehavior::Always:
        break;
    }

    return true;
}

void RenderScene::MarkRowShape(uint32 row, uint64 frame, ShapeCause cause) noexcept {
    shapeFrame_[row] = frame;
    if (!ShadowSees(row, cause)) {
        return;
    }

    shadowShapeFrame_[row] = frame;
    if (kind_[row] == RenderInstanceKind::InstancedStaticMesh) {
        groups_[row]->MarkRowShape(frame);
    }
}

void RenderScene::MarkShapeDirty(uint32 row, uint64 frame, ShapeCause cause) noexcept {
    MarkRowShape(row, frame, cause);
    virtualTextureRows_.Touch(row);
    MarkDirty(row, frame);
}

void RenderScene::UpdateWorldState(uint32 row) noexcept {
    const RenderLocalBounds& bounds = localBounds_[row];
    if (kind_[row] == RenderInstanceKind::InstancedStaticMesh) {
        // 묶음의 상자는 인스턴스 상자의 합이다(55.3절). localBounds_는 메시의 상자다.
        RenderInstanceGroup& group = *groups_[row];
        group.UpdateBounds(bounds, localToWorld_[row], scheduler_);
        meshBounds_[row] = group.RelativeBounds();
        meshBounds_[row].origin = meshBounds_[row].origin + localToWorld_[row].GetTranslation();
    } else {
        const BoxSphereBounds<double> local{bounds.center, bounds.extent, bounds.sphereRadius};
        meshBounds_[row] = TransformBoxSphereBounds(local, localToWorld_[row]);
    }

    UpdatePaddedBounds(row);
    negativeDeterminant_[row] = localToWorld_[row].Determinant() < 0.0;
}

void RenderScene::UpdatePaddedBounds(uint32 row) noexcept {
    RowSections& sections = rows_[row];
    // 변위의 길이는 인스턴스에서 가장 크게 늘어난 축을 따라 커진다(PolyteLargestScale).
    double scaleSquared = 0.0;
    for (int axis = 0; axis < 3; ++axis) {
        scaleSquared =
            math::Max(scaleSquared, localToWorld_[row].GetScaledAxis(axis).LengthSquared());
    }

    sections.boundsPad = sections.worldOffsetExtent +
                         static_cast<float>(sections.displacementReach * math::Sqrt(scaleSquared));
    const double pad = sections.boundsPad;
    BoxSphereBounds<double>& bounds = worldBounds_[row];
    bounds = meshBounds_[row];
    if (pad > 0.0) {
        bounds.boxExtent = bounds.boxExtent + Vec3d(pad, pad, pad);
        bounds.sphereRadius += pad * math::Sqrt(3.0);
    }
}

double RenderScene::WorldOffsetDisableDistanceSquared(uint32 row) const noexcept {
    const double distance = worldOffsetDisableDistance_[row];
    if (distance <= 0.0) {
        return 0.0;
    }

    // 배율이 0이면 늘 꺼진다. 0은 "끄기 거리 없음"이라 아주 작은 값으로 둔다.
    return math::Max(math::Square(distance * viewDistanceScale_), MinDisableDistanceSquared);
}

const RenderLightmapAtlasDesc& RenderScene::LightmapAtlasOf(uint32 row) const noexcept {
    // 쓰는 인스턴스가 있는 atlas는 지울 수 없어 늘 있다(RenderLightmapAtlasTable).
    const RenderLightmapAtlasDesc* atlas = lightmapAtlases_->Find(staticLighting_[row].atlas);
    ROCKS_ASSERT(atlas != nullptr);
    return *atlas;
}

const char*
RenderScene::StaticLightingViolation(RenderInstanceKind kind, const RenderMesh* mesh,
                                     const RenderStaticLightingDesc& lighting,
                                     const RenderUnbuiltLightmapDesc& unbuilt) const noexcept {
    if (unbuilt.innerResolution != 0 &&
        (!CanHaveLightmap(kind) || unbuilt.innerResolution > RenderUnbuiltLightmapMaxResolution ||
         static_cast<uint32>(unbuilt.mark) >= RenderLightmapTexelMarkCount ||
         unbuilt.texCoordIndex >= mesh->texCoordCount)) {
        return "the unbuilt lightmap needs a static mesh or a spline mesh with the lightmap "
               "texture "
               "coordinate channel, a supported resolution and a known texel mark";
    }

    if (lighting.atlas.IsNull()) {
        return nullptr;
    }

    if (!CanHaveLightmap(kind)) {
        return "only a static mesh or a spline mesh can have a lightmap";
    }

    if (lightmapAtlases_ == nullptr || lightmapAtlases_->Find(lighting.atlas) == nullptr) {
        return "lightmap atlas id is not live";
    }

    if (lighting.texCoordIndex >= mesh->texCoordCount) {
        return "the mesh does not have the lightmap texture coordinate channel";
    }

    if ((lighting.shadowChannelMask & ~RenderStaticShadowChannelMask) != 0) {
        return "the static shadow channel mask has bits outside the four channels";
    }

    bool finite =
        lighting.coordinateScaleBias.IsFinite() && lighting.invUniformPenumbraSize.IsFinite();
    for (uint32 index = 0; index < RenderLightmapCoefficientCount; ++index) {
        finite = finite && lighting.scaleVectors[index].IsFinite() &&
                 lighting.addVectors[index].IsFinite();
    }

    return finite ? nullptr : "a lightmap value is not finite";
}

Result<void> RenderScene::SetParticleDraws(Span<const ParticleRowDraws> draws,
                                           uint64 frame) noexcept {
    // 용량을 먼저 확보한다(실패하면 직전 프레임 항목이 남지 않게 모두 비운다).
    Result<void> reserved =
        particleDrawRows_.TryEnsureCapacity(particleDrawRows_.Size() + draws.Size());
    for (usize index = 0; reserved && index < draws.Size(); ++index) {
        reserved = rows_[draws[index].row].items.TryEnsureCapacity(draws[index].items.Size());
    }

    for (const uint32 row : particleDrawRows_) {
        if (kind_[row] == RenderInstanceKind::Particles) {
            rows_[row].items.Clear();
        }
    }

    if (!reserved) {
        particleDrawRows_.Clear();
        return reserved;
    }

    const usize dirtyCount = dirtyRows_.Size();
    const usize previousCount = particleDrawRows_.Size();
    for (const ParticleRowDraws& draw : draws) {
        RowSections& sections = rows_[draw.row];
        (void)sections.items.TryAppend(draw.items);
        PushReserved(particleDrawRows_, draw.row);
        const float extent = draw.worldOffsetActive ? draw.worldOffsetExtent : 0.0f;
        if (extent != sections.worldOffsetExtent ||
            draw.worldOffsetActive != sections.worldOffsetActive) {
            sections.worldOffsetActive = draw.worldOffsetActive;
            sections.rayWorldOffsetActive = draw.worldOffsetActive;
            sections.worldOffsetExtent = extent;
            sections.firstLodWorldOffsetActive = draw.worldOffsetActive;
            sections.firstLodWorldOffsetExtent = extent;
            UpdatePaddedBounds(draw.row);
            MarkShapeDirty(draw.row, frame);
        }
    }

    for (usize index = previousCount; index < particleDrawRows_.Size(); ++index) {
        particleDrawRows_[index - previousCount] = particleDrawRows_[index];
    }

    (void)particleDrawRows_.TryResize(draws.Size());
    if (dirtyRows_.Size() != dirtyCount) {
        dirtyRows_.Sort();
    }

    return Result<void>::Success();
}

const char* RenderScene::AddKindViolation(const RenderInstanceDesc& desc,
                                          const RenderMeshTable& meshes,
                                          const RenderMaterialTable& materials) noexcept {
    if (desc.kind == RenderInstanceKind::Particles) {
        // 입자 물체(53.13절)는 메시와 section이 없다. 그릴 것은 프레임마다 묶음이 정한다.
        if (!desc.mesh.IsNull() || !desc.sectionMaterials.IsEmpty() ||
            !desc.polyteSectionMaterials.IsEmpty()) {
            return "a particle instance has no mesh and no section materials";
        }

        if (!desc.sectionStates.IsEmpty()) {
            return "a particle instance has no section states";
        }

        return IsValidLocalBounds(desc.localBounds) ? nullptr
                                                    : "the particle bounds are not finite";
    }

    if (desc.kind != RenderInstanceKind::StaticMesh &&
        desc.kind != RenderInstanceKind::SkinnedMesh &&
        desc.kind != RenderInstanceKind::InstancedStaticMesh &&
        desc.kind != RenderInstanceKind::SplineMesh) {
        return "unknown instance kind";
    }

    if (desc.kind == RenderInstanceKind::SplineMesh &&
        (!IsFiniteSplineMesh(desc.splineMesh) || !IsValidLocalBounds(desc.localBounds))) {
        return "the spline mesh curve or its bounds are not finite";
    }

    if (const char* reason =
            MeshSectionsViolation(desc.kind, meshes.Find(desc.mesh), desc.sectionMaterials,
                                  desc.sectionStates, materials);
        reason != nullptr) {
        return reason;
    }

    return PolyteOverrideViolation(desc.flags, desc.sectionMaterials.Size(),
                                   desc.polyteSectionMaterials, materials);
}

graphics::CullMode RenderScene::ObjectCull(uint32 row) const noexcept {
    const bool isMirrored =
        negativeDeterminant_[row] !=
        (IsSplineMesh(row) && IsSplineMeshStartMirrored(splines_[row]->current));
    return isMirrored ? graphics::CullMode::Front : graphics::CullMode::Back;
}

RenderMaterialChange RenderScene::ChangeOf(const RowSections& sections,
                                           const RenderMaterialTable& materials,
                                           RenderMaterialChange defaultChange) const noexcept {
    RenderMaterialChange change = RenderMaterialChange::None;
    for (usize section = 0;
         change != RenderMaterialChange::Structure && section < sections.materials.Size();
         ++section) {
        const RenderMaterialChange own = ChangeOf(sections.materials[section], materials);
        const RenderMaterialChange substitute =
            sections.states[section].verdict == RenderMaterialVerdict::Skip
                ? defaultChange
                : RenderMaterialChange::None;
        const RenderMaterialChange larger = own > substitute ? own : substitute;
        change = larger > change ? larger : change;
    }

    return change;
}

RenderMaterialChange RenderScene::ChangeOf(RenderMaterialId id,
                                           const RenderMaterialTable& materials) const noexcept {
    const RenderMaterialChange change = materials.ChangeOf(id);
    if (change != RenderMaterialChange::None || !parameterCollections_.HasChanged()) {
        return change;
    }

    const RenderMaterial* const material = materials.Find(id);
    return material != nullptr && MaterialValuesShapeDepth(material->traits) &&
                   parameterCollections_.HasChanged(*material)
               ? RenderMaterialChange::ShadowValues
               : RenderMaterialChange::None;
}

void RenderScene::DropSectionCounts(RowSections& sections) noexcept {
    missingDefault_ -= sections.missingDefault;
    sections.missingDefault = 0;
    waiting_ -= sections.waiting;
    sections.waiting = 0;
    skySections_ -= sections.sky;
    sections.sky = 0;
}

void RenderScene::ReportSectionChoice(uint32 row, uint32 order, uint32 section,
                                      const SectionState& state,
                                      RenderMaterialId own) const noexcept {
    // 행의 메시는 번호로 안다. 목록의 다른 LOD만 이름을 적는다.
    constexpr StringView LodNames[RenderMaxInstanceLods] = {"",       " LOD 1", " LOD 2", " LOD 3",
                                                            " LOD 4", " LOD 5", " LOD 6", " LOD 7"};
    const StringView lodName =
        order == 0 ? LodNames[0] : LodNames[instanceLods_.Lods(row)[order].lod];
    const bool substituted = state.choice == SectionMaterialChoice::EngineDefault;
    const bool isPolyteOnly = (flags_[row] & RenderInstancePolyteOnly) != 0;
    if (state.choice == SectionMaterialChoice::MissingDefault) {
        Log::Error(LogRenderer,
                   "Render instance {Index}:{Generation}{Lod} section {Section} needs the engine "
                   "default material ({Reason}, material {Material}:{MaterialGeneration}) "
                   "but it is not in the material table or cannot be drawn",
                   row, generation_[row], lodName, section, RenderMaterialReasonName(state.reason),
                   own.slot.index, own.slot.generation);
    } else if (substituted && isPolyteOnly && state.reason != RenderMaterialReason::Compiling &&
               state.reason != RenderMaterialReason::CompileFailed) {
        // 이 행은 기본 머티리얼로 그리지 않는다. 지형을 heightmap으로 그린다(지형 16.6절).
        Log::Info(LogRenderer,
                  "Render instance {Index}:{Generation}{Lod} section {Section} is not drawn "
                  "with Polyte: {Reason} (material {Material}:{MaterialGeneration})",
                  row, generation_[row], lodName, section, RenderMaterialReasonName(state.reason),
                  own.slot.index, own.slot.generation);
    } else if (substituted && state.reason != RenderMaterialReason::Compiling &&
               state.reason != RenderMaterialReason::CompileFailed) {
        // 컴파일 중은 로그가 없고 빠진 묶음은 머티리얼 판정이 Error를 한 번
        // 남겼다(MaterialSystem 11.6절 MDS7).
        Log::Warning(LogRenderer,
                     "Render instance {Index}:{Generation}{Lod} section {Section} is drawn with "
                     "the engine default material: {Reason} (material "
                     "{Material}:{MaterialGeneration})",
                     row, generation_[row], lodName, section,
                     RenderMaterialReasonName(state.reason), own.slot.index, own.slot.generation);
    } else if (state.choice == SectionMaterialChoice::Wait) {
        Log::Info(LogRenderer,
                  "Render instance {Index}:{Generation}{Lod} section {Section} waits: {Reason} "
                  "(material {Material}:{MaterialGeneration})",
                  row, generation_[row], lodName, section, RenderMaterialReasonName(state.reason),
                  own.slot.index, own.slot.generation);
    }
}

void RenderScene::BuildSectionItems(uint32 row, uint32 order, RenderMeshId mesh,
                                    RowSections& sections, const RenderMaterialTable& materials,
                                    SectionMaterialSummary& summary) noexcept {
    DropSectionCounts(sections);
    sections.items.Clear();
    const bool isPolyteOnly = (flags_[row] & RenderInstancePolyteOnly) != 0;
    const graphics::CullMode objectCull = ObjectCull(row);
    for (uint32 section = 0; section < sections.materials.Size(); ++section) {
        // 숨겼거나 메시가 끈 섹션(49.10절 SP-RN2d)은 항목이 없어 모든 pass에서 빠지고, 대기·WPO
        // 변위에도 세지 않는다.
        if (!sections.states[section].IsDrawn()) {
            continue;
        }

        const RenderMaterialId own = sections.materials[section];
        const MeshSectionMaterial chosen = ChooseMeshSectionMaterial(materials, own, isPolyteOnly);
        SectionState state;
        state.verdict = chosen.verdict;
        state.reason = chosen.reason;
        state.choice = chosen.choice;
        // Volume 영역은 볼륨 안개 voxel화 항목 하나만 갖는다(40.5i절 VF5 — 엔진 기본 머티리얼로
        // 바꾸지 않는다).
        const RenderMaterial* const ownMaterial = own.IsNull() ? nullptr : materials.Find(own);
        const bool volume =
            ownMaterial != nullptr && ownMaterial->traits.domain == MaterialDomain::Volume;
        const bool substituted = chosen.choice == SectionMaterialChoice::EngineDefault;
        const RenderMaterialId id = chosen.id;
        const RenderMaterial* const material = chosen.material;
        SectionState& previous = sections.states[section];
        if (state.verdict != previous.verdict || state.reason != previous.reason ||
            state.choice != previous.choice) {
            // 첫 LOD가 같은 머티리얼로 이미 남긴 로그는 되풀이하지 않는다.
            if (order == 0 || !Contains(rows_[row].materials.View(), own)) {
                ReportSectionChoice(row, order, section, state, own);
            }

            state.flags = previous.flags;
            previous = state;
        }

        if (state.choice == SectionMaterialChoice::MissingDefault) {
            ++sections.missingDefault;
        }

        if (state.choice == SectionMaterialChoice::Wait) {
            ++sections.waiting;
        }

        if (volume) {
            summary.polyteSupported = false;
            if (state.choice == SectionMaterialChoice::Own) {
                (void)sections.items.TryPushBack(DrawItemKey{
                    MeshPass::VolumetricFogVoxelize, mesh, graphics::CullMode::None, own, section});
            }

            continue;
        }

        if (state.choice != SectionMaterialChoice::Own && !substituted) {
            summary.polyteSupported = false;
            continue;
        }

        summary.Add(*material, evaluateWorldOffset_[row]);

        // 양면 머티리얼은 컬하지 않는다(21.3절 — UE DepthRendering.cpp:1016–1017).
        const graphics::CullMode cull =
            material->state.twoSided ? graphics::CullMode::None : objectCull;
        // custom depth(51.9.5절 PP6b)는 물·반투명 section도 같은 규칙이라 갈래 앞에서 넣는다.
        if (customDepth_[row].enabled && CustomDepthPassNeeded(material->traits)) {
            (void)sections.items.TryPushBack(
                CustomDepthItem(material->traits, mesh, cull, id, section));
        }

        // 투명 section은 투명 항목 하나다(28.3절 — depth·velocity·base·그림자가 아니다). 굴절
        // 머티리얼은 굴절 누적 항목도 갖는다(28.4절).
        if (TranslucentPassNeeded(material->traits)) {
            (void)sections.items.TryPushBack(WithLightmap(
                row, *material, DrawItemKey{MeshPass::Translucent, mesh, cull, id, section}));
            if (DistortionPassNeeded(material->traits)) {
                (void)sections.items.TryPushBack(
                    DrawItemKey{MeshPass::Distortion, mesh, cull, id, section});
            }

            if (TranslucentVelocityPassNeeded(material->traits)) {
                (void)sections.items.TryPushBack(
                    DrawItemKey{MeshPass::TranslucentVelocity, mesh, cull, id, section});
            }

            if (RadiaFrontLayerPassNeeded(material->traits)) {
                (void)sections.items.TryPushBack(
                    DrawItemKey{MeshPass::RadiaFrontLayer, mesh, cull, id, section});
            }

            (void)sections.items.TryPushBack(
                WireframeItem(material->traits, mesh, cull, id, section));
            (void)sections.items.TryPushBack(HitProxyItem(
                MeshPass::HitProxyTranslucent, material->traits, mesh, cull, id, section));
            continue;
        }

        // 그림자 depth(26.5절): 물체의 그림자 플래그는 caster 판정이 거른다. 메시가 그림자를 끈
        // 섹션만 항목이 없다.
        const auto addShadowItem = [&]() noexcept {
            if (sections.states[section].CastsShadow()) {
                (void)sections.items.TryPushBack(
                    ShadowDepthMaterialNeeded(material->traits)
                        ? DrawItemKey{MeshPass::ShadowMaterial, mesh, cull, id, section}
                        : DrawItemKey{MeshPass::ShadowDepth, mesh, cull, {}, section});
            }
        };

        // 물 section(32.13절 RS9d3a)은 물 항목과 그림자 항목이다(UE SingleLayerWaterPass — depth
        // prepass·velocity·base pass에 오지 않는다).
        if (SingleLayerWaterPassNeeded(material->traits)) {
            (void)sections.items.TryPushBack(WithLightmap(
                row, *material, DrawItemKey{MeshPass::SingleLayerWater, mesh, cull, id, section}));
            addShadowItem();
            (void)sections.items.TryPushBack(
                WireframeItem(material->traits, mesh, cull, id, section));
            (void)sections.items.TryPushBack(
                HitProxyItem(MeshPass::HitProxy, material->traits, mesh, cull, id, section));
            continue;
        }

        // 하늘 section(53.2절 FU2)은 base pass 끝에서 깊이 쓰기 없이 그린다. 그림자도 없다(UE
        // ShouldIncludeMaterialInDefaultOpaquePass — 모든 불투명 pass가 하늘을 뺀다).
        if (SkyPassNeeded(material->traits)) {
            (void)sections.items.TryPushBack(DrawItemKey{MeshPass::Sky, mesh, cull, id, section});
            (void)sections.items.TryPushBack(
                WireframeItem(material->traits, mesh, cull, id, section));
            (void)sections.items.TryPushBack(
                HitProxyItem(MeshPass::HitProxy, material->traits, mesh, cull, id, section));
            ++sections.sky;
            continue;
        }

        (void)sections.items.TryPushBack(DepthItem(material->traits, mesh, cull, id, section));
        // 마스크·WPO·PDO section은 위치 전용 velocity가 틀린 값을 쓰고 temporal 반응성은 머티리얼이
        // 화소마다 정하므로(54.6절) 머티리얼 velocity다(53.5절). motion vector offset을 내면 그
        // pass다(54.7절). 위치 전용 항목은 화소 애니메이션
        // 머티리얼만 번호를 갖는다(54.1절 5 — 그 묶음의 그리기가 표시를 쓴다).
        const bool materialVelocity = OpaqueMaterialVelocityNeeded(material->traits);
        const bool pixelAnimation = material->traits.hasPixelAnimation;
        (void)sections.items.TryPushBack(
            materialVelocity ? DrawItemKey{MotionVectorOffsetPassNeeded(material->traits)
                                               ? MeshPass::MotionVectorOffset
                                               : MeshPass::MaterialVelocity,
                                           mesh, cull, id, section}
                             : DrawItemKey{MeshPass::Velocity, mesh, cull,
                                           pixelAnimation ? id : RenderMaterialId{}, section});
        (void)sections.items.TryPushBack(BasePassItem(row, mesh, section, *material, id, cull));
        addShadowItem();
        (void)sections.items.TryPushBack(WireframeItem(material->traits, mesh, cull, id, section));
        (void)sections.items.TryPushBack(
            HitProxyItem(MeshPass::HitProxy, material->traits, mesh, cull, id, section));
    }

    missingDefault_ += sections.missingDefault;
    waiting_ += sections.waiting;
    skySections_ += sections.sky;
}

uint32 RenderScene::UnsupportedFlagsOf(uint32 row) const noexcept {
    const uint32 lods = 1 + static_cast<uint32>(CoarserLods(row).Size());
    bool castsShadow = LodSectionStates(row, 0).IsEmpty();
    for (uint32 order = 0; order < lods; ++order) {
        for (const SectionState& state : LodSectionStates(row, order)) {
            castsShadow = castsShadow || state.CastsShadow();
        }
    }

    return castsShadow ? 0u
                       : RenderInstanceCastShadow | RenderInstanceCastVolumetricTranslucentShadow;
}

bool RenderScene::RebuildDrawItems(uint32 row, const RenderMaterialTable& materials) noexcept {
    RowSections& sections = rows_[row];
    ++sections.materialStamp;
    sections.indirectStamp += UsesIndirectMesh(row) ? 0u : 1u;
    MarkSectionsChanged(row);
    SectionMaterialSummary first;
    first.polyteSupported = !sections.materials.IsEmpty();
    BuildSectionItems(row, 0, mesh_[row], sections, materials, first);
    // 거리장과 Polyte, 광선 장면, voxel은 첫 LOD만 그린다(55.6절).
    SectionMaterialSummary whole = first;
    const Span<RowSections> coarser = CoarserLods(row);
    for (uint32 index = 0; index < coarser.Size(); ++index) {
        BuildSectionItems(row, index + 1, instanceLods_.Lods(row)[index + 1].mesh, coarser[index],
                          materials, whole);
    }

    ++drawItemRebuilds_;
    // Polyte 대체 머티리얼이다(Docs/Design/Polyte 12.3절). 쓰는 행의 값은 어느 쪽으로 그려도 맞게
    // 둘을 합친다. 대체는 행의 메시에만 있다.
    SectionMaterialSummary overrides;
    const bool applies = RebuildPolyteItems(row, materials, overrides);
    const PolyteMaterials polyte = applies ? overrides.Polyte() : first.Polyte();
    const bool allowsMasked =
        polyteOverrideRules_.allowMasked || (flags_[row] & RenderInstancePolyteForceMasked) != 0;
    const bool uses =
        applies && overrides.hasPolyteShaders &&
        (polyte == PolyteMaterials::Opaque || (polyte == PolyteMaterials::Masked && allowsMasked));
    const bool rayWorldOffsetActive = first.worldOffsetActive;
    const bool distanceField = uses ? overrides.HasDistanceField() : first.HasDistanceField();
    if (uses) {
        first.MergeMotion(overrides);
        whole.MergeMotion(overrides);
    }

    const float firstExtent = first.WorldOffsetExtent();
    const float extent = whole.WorldOffsetExtent();
    const uint32 hiddenFlags = UnsupportedFlagsOf(row);
    // GPU Scene과 bounds, 거리장이 읽는 값이다. 화소 애니메이션과 광선의 WPO는 프레임마다 읽는다.
    const bool changed = hiddenFlags != hiddenFlags_[row] || extent != sections.worldOffsetExtent ||
                         whole.displacementReach != sections.displacementReach ||
                         whole.worldOffsetActive != sections.worldOffsetActive ||
                         whole.worldOffsetAlways != sections.worldOffsetAlways ||
                         firstExtent != sections.firstLodWorldOffsetExtent ||
                         first.worldOffsetActive != sections.firstLodWorldOffsetActive ||
                         distanceField != sections.distanceField || polyte != sections.polyte ||
                         uses != sections.usesPolyteOverride;
    hiddenFlags_[row] = hiddenFlags;
    sections.polyte = polyte;
    sections.distanceField = distanceField;
    sections.worldOffsetActive = whole.worldOffsetActive;
    sections.rayWorldOffsetActive = rayWorldOffsetActive;
    sections.worldOffsetExtent = extent;
    sections.worldOffsetAlways = whole.worldOffsetAlways;
    sections.firstLodWorldOffsetActive = first.worldOffsetActive;
    sections.firstLodWorldOffsetExtent = firstExtent;
    sections.displacementReach = whole.displacementReach;
    sections.pixelAnimation = whole.pixelAnimation;
    sections.animatesPixelShape = whole.animatesPixelShape;
    sections.appliesPolyteOverride = applies;
    sections.usesPolyteOverride = uses;
    if (changed) {
        UpdatePaddedBounds(row);
    }

    return changed;
}

DrawItemKey RenderScene::WithLightmap(uint32 row, const RenderMaterial& material,
                                      DrawItemKey item) const noexcept {
    if (HasLightmap(row) && StaticLightingPassNeeded(material.traits)) {
        item.lightmapAtlas = staticLighting_[row].atlas;
        item.lightmapTexCoordPair = staticLighting_[row].texCoordIndex / TexCoordsPerVertexStream;
    }

    return item;
}

DrawItemKey RenderScene::BasePassItem(uint32 row, RenderMeshId mesh, uint32 section,
                                      const RenderMaterial& material, RenderMaterialId id,
                                      graphics::CullMode cull) const noexcept {
    DrawItemKey item =
        WithLightmap(row, material, DrawItemKey{MeshPass::BasePass, mesh, cull, id, section});
    // 밀도 보기의 정점 배치도 이 항목을 쓴다(Ignis 14.19.3절). 라이트맵으로 그리지 않는 항목은
    // atlas가 null이라 base pass가 이 쌍을 읽지 않는다.
    item.lightmapTexCoordPair = LightmapTexCoordIndex(row) / TexCoordsPerVertexStream;
    return item;
}

void RenderScene::MarkSectionsChanged(uint32 row) noexcept {
    virtualTextureRows_.Touch(row);
    if (!sectionsChanged_[row]) {
        sectionsChanged_[row] = true;
        PushReserved(changedSectionRows_, row);
    }
}

void RenderScene::ClearChangedSectionRows() noexcept {
    for (const uint32 row : changedSectionRows_) {
        sectionsChanged_[row] = false;
    }

    changedSectionRows_.Clear();
}

void RenderScene::TakeSkinSlot(uint32 row) noexcept {
    if (freeSkinSlots_.IsEmpty()) {
        skinSlot_[row] = skinSlotCount_++;
        return;
    }

    skinSlot_[row] = freeSkinSlots_.Last();
    (void)freeSkinSlots_.TryPopBack();
}

void RenderScene::RemoveRow(uint32 row, RenderMeshTable& meshes,
                            RenderMaterialTable& materials) noexcept {
    alive_[row] = false;
    ReleaseInstanceLods(row, meshes, materials);
    instanceLods_.Remove(row);
    ResetRowLods(row, meshes);
    virtualTextureRows_.Remove(row);
    MarkSectionsChanged(row);
    if (kind_[row] != RenderInstanceKind::Particles) {
        meshes.RemoveUser(mesh_[row]);
    }

    ReleaseIndirectMesh(row, meshes, materials);
    FailMeshPrepare(row, meshes, materials);
    SetPolyteOverride(row, {}, materials);
    SetStaticLighting(row, {}, {});
    RowSections& sections = rows_[row];
    for (const RenderMaterialId material : sections.materials) {
        if (!material.IsNull()) {
            materials.RemoveUser(material);
        }
    }

    DropSectionCounts(sections);
    sections.materials.Clear();
    sections.states.Clear();
    sections.items.Clear();
    ResetSkin(row);
    if (skinSlot_[row] != NoSkinSlot) {
        PushReserved(freeSkinSlots_, skinSlot_[row]);
        skinSlot_[row] = NoSkinSlot;
    }

    --liveCount_;
    PushReserved(removedRows_, row);
}

void RenderScene::ApplyMeshUpdates(const SceneChangeList& changes, RenderMeshTable& meshes,
                                   RenderMaterialTable& materials, uint64 frame) noexcept {
    for (const RenderInstanceMeshUpdate& update : changes.meshUpdates) {
        if (!CheckLive(update.id, "mesh update")) {
            continue;
        }

        const uint32 row = update.id.slot.index;
        if (const char* reason = MeshUpdateViolation(update, meshes, materials);
            reason != nullptr) {
            // 부르는 쪽은 거부를 알 수 없어 곧 옛 메시를 지운다. 행을 남기면 지울 수 없는 메시가
            // 된다.
            ++contractViolations_;
            Log::Error(LogRenderer,
                       "Render scene removes instance {Index}:{Generation} because its mesh update "
                       "is not valid: {Reason}",
                       update.id.slot.index, update.id.slot.generation, reason);
            RemoveTouchedRow(row, meshes, materials);
            continue;
        }

        // 새 것의 사용자를 먼저 센다. 두 메시가 같을 수 있다.
        const bool usedIndirectMesh = UsesIndirectMesh(row);
        const RenderMesh* const mesh = meshes.Find(update.mesh);
        meshes.AddUser(update.mesh);
        meshes.RemoveUser(mesh_[row]);
        mesh_[row] = update.mesh;
        SetSections(row, mesh, update.sectionMaterials, update.sectionStates, materials);
        // LOD 목록은 첫 LOD가 행의 메시일 때만 고른다(55.6절).
        ResetRowLods(row, meshes);
        SetPolyteOverride(row, update.polyteSectionMaterials, materials);
        SetStaticLighting(row, update.staticLighting, update.unbuiltLightmap);
        flags_[row] = virtualTextureRows_.SetFlags(row, update.flags);
        // 스플라인 메시의 bounds는 곡선이 정한다. 부르는 쪽이 준 값을 그대로 쓴다.
        if (kind_[row] != RenderInstanceKind::SplineMesh) {
            localBounds_[row] = mesh->bounds;
        }

        // pose와 천 결과는 옛 메시의 본과 정점에 맞춘 값이다.
        ResetSkin(row);
        skins_[row].meshFrame = frame;
        ResetCloth(row);
        UpdateWorldState(row);
        (void)RebuildDrawItems(row, materials);
        // Polyte에서 보통 메시로 바꾸면 이제부터 간접 메시를 찍는다.
        rows_[row].indirectStamp += UsesIndirectMesh(row) && !usedIndirectMesh ? 1u : 0u;
        MarkShapeDirty(row, frame);
    }
}

void RenderScene::ApplyIndirectMeshes(const SceneChangeList& changes, RenderMeshTable& meshes,
                                      RenderMaterialTable& materials) noexcept {
    for (const RenderInstanceIndirectMesh& update : changes.indirectMeshes) {
        if (!CheckLive(update.id, "indirect mesh")) {
            continue;
        }

        const uint32 row = update.id.slot.index;
        if (update.mesh.IsNull()) {
            rows_[row].indirectStamp += UsesIndirectMesh(row) ? 1u : 0u;
            ReleaseIndirectMesh(row, meshes, materials);
            continue;
        }

        const RenderInstanceKind kind = kind_[row];
        const RenderMesh* const mesh = meshes.Find(update.mesh);
        const char* const reason =
            kind == RenderInstanceKind::Particles || kind == RenderInstanceKind::SkinnedMesh
                ? "only instances of static meshes have an indirect mesh"
                : MeshSectionsViolation(kind, mesh, update.sectionMaterials, update.sectionStates,
                                        materials);
        if (reason != nullptr) {
            Violation("indirect mesh", update.id, reason);
            continue;
        }

        // 새 것의 사용자를 먼저 센다. 앞의 것과 같을 수 있다.
        meshes.AddUser(update.mesh);
        for (const RenderMaterialId material : update.sectionMaterials) {
            if (!material.IsNull()) {
                materials.AddUser(material);
            }
        }

        ReleaseIndirectMesh(row, meshes, materials);
        RowIndirectMesh& indirect = *indirectRows_[row];
        indirect.mesh = update.mesh;
        (void)indirect.materials.TryAppend(update.sectionMaterials);
        for (usize section = 0; section < update.sectionMaterials.Size(); ++section) {
            SectionState state;
            state.flags = SectionFlagsOf(*mesh, update.sectionStates, section);
            (void)indirect.states.TryPushBack(state);
        }

        RebuildIndirectItems(row, materials);
    }
}

uint8 RenderScene::SectionFlagsOf(const RenderMesh& mesh, Span<const uint8> states,
                                  usize section) noexcept {
    const RenderMeshSection& own = mesh.sections[section];
    return static_cast<uint8>((states.IsEmpty() ? 0u : uint32{states[section]}) |
                              (own.disabled ? uint32{SectionDisabledByMesh} : 0u) |
                              (own.castShadow ? 0u : uint32{SectionCastsNoShadow}) |
                              (own.visibleInRayTracing ? 0u : uint32{SectionHiddenFromRays}));
}

void RenderScene::ReleaseIndirectMesh(uint32 row, RenderMeshTable& meshes,
                                      RenderMaterialTable& materials) noexcept {
    RowIndirectMesh* const indirect = indirectRows_[row].Get();
    if (indirect == nullptr || indirect->mesh.IsNull()) {
        return;
    }

    meshes.RemoveUser(indirect->mesh);
    for (const RenderMaterialId material : indirect->materials) {
        if (!material.IsNull()) {
            materials.RemoveUser(material);
        }
    }

    indirect->mesh = {};
    indirect->materials.Clear();
    indirect->states.Clear();
    indirect->items.Clear();
    indirect->waiting = 0;
}

void RenderScene::RebuildIndirectItems(uint32 row, const RenderMaterialTable& materials) noexcept {
    RowIndirectMesh* const indirect = indirectRows_[row].Get();
    if (indirect == nullptr || indirect->mesh.IsNull()) {
        return;
    }

    rows_[row].indirectStamp += UsesIndirectMesh(row) ? 1u : 0u;
    indirect->items.Clear();
    indirect->waiting = 0;
    const graphics::CullMode objectCull = ObjectCull(row);
    for (uint32 section = 0; section < indirect->materials.Size(); ++section) {
        if (!indirect->states[section].IsDrawn()) {
            continue;
        }

        // 판정의 로그는 그리는 메시와 머티리얼 테이블이 남긴다.
        const MeshSectionMaterial chosen =
            ChooseMeshSectionMaterial(materials, indirect->materials[section], false);
        indirect->waiting += chosen.choice == SectionMaterialChoice::Wait ? 1u : 0u;
        if (chosen.choice != SectionMaterialChoice::Own &&
            chosen.choice != SectionMaterialChoice::EngineDefault) {
            continue;
        }

        // 불투명과 마스크 section만 카드와 voxel에 남는다(DrawItems에서 읽는 것과 같다).
        const auto& traits = chosen.material->traits;
        if (traits.domain == MaterialDomain::Volume || TranslucentPassNeeded(traits) ||
            SingleLayerWaterPassNeeded(traits) || SkyPassNeeded(traits)) {
            continue;
        }

        const graphics::CullMode cull =
            chosen.material->state.twoSided ? graphics::CullMode::None : objectCull;
        (void)indirect->items.TryPushBack(
            DepthItem(traits, indirect->mesh, cull, chosen.id, section));
        (void)indirect->items.TryPushBack(
            DrawItemKey{MeshPass::BasePass, indirect->mesh, cull, chosen.id, section});
    }
}

const char* RenderScene::MeshUpdateViolation(const RenderInstanceMeshUpdate& update,
                                             const RenderMeshTable& meshes,
                                             const RenderMaterialTable& materials) const noexcept {
    const RenderInstanceKind kind = kind_[update.id.slot.index];
    if (kind == RenderInstanceKind::Particles) {
        return "a particle instance has no mesh";
    }

    const RenderMesh* const mesh = meshes.Find(update.mesh);
    if (const char* reason = MeshSectionsViolation(kind, mesh, update.sectionMaterials,
                                                   update.sectionStates, materials);
        reason != nullptr) {
        return reason;
    }

    if (const char* reason = PolyteOverrideViolation(update.flags, update.sectionMaterials.Size(),
                                                     update.polyteSectionMaterials, materials);
        reason != nullptr) {
        return reason;
    }

    return StaticLightingViolation(kind, mesh, update.staticLighting, update.unbuiltLightmap);
}

void RenderScene::RemoveTouchedRow(uint32 row, RenderMeshTable& meshes,
                                   RenderMaterialTable& materials) noexcept {
    // 변경 행 목록에는 살아 있는 행만, 제거 행 목록에는 행마다 한 번만 둔다. 거부된 갱신만 여기로
    // 오므로 목록을 훑어도 된다.
    const usize removedCount = removedRows_.Size();
    bool isListed = false;
    for (const uint32 removed : removedRows_) {
        isListed = isListed || removed == row;
    }

    RemoveRow(row, meshes, materials);
    if (isListed) {
        (void)removedRows_.TryResize(removedCount);
    }

    for (usize index = 0; index < dirtyRows_.Size(); ++index) {
        if (dirtyRows_[index] == row) {
            dirtyRows_[index] = dirtyRows_.Last();
            (void)dirtyRows_.TryPopBack();
            break;
        }
    }

    dirtyFrame_[row] = 0;
}

void RenderScene::SetSections(uint32 row, const RenderMesh* mesh,
                              Span<const RenderMaterialId> sectionMaterials,
                              Span<const uint8> sectionStates,
                              RenderMaterialTable& materials) noexcept {
    RowSections& sections = rows_[row];
    sections.hasPolyteMesh = mesh != nullptr && mesh->polyteRow != NoPolyteMesh;
    // 자리는 모두 Reserve가 잡았다.
    keptMaterials_.Clear();
    (void)keptMaterials_.TryAppend(sections.materials.View());
    keptStates_.Clear();
    (void)keptStates_.TryAppend(sections.states.View());
    sections.materials.Clear();
    (void)sections.materials.TryAppend(sectionMaterials);
    sections.states.Clear();
    for (usize section = 0; section < sectionMaterials.Size(); ++section) {
        // 처음 보는 머티리얼은 Draw로 둔다. 그리지 못하면 상태가 바뀌어 로그가 한 번 남는다. 앞에
        // 있던 머티리얼은 판정을 이어받아 메시를 바꿀 때마다 같은 로그를 되풀이하지 않는다.
        SectionState state{RenderMaterialVerdict::Draw, RenderMaterialReason::None};
        for (usize kept = 0; kept < keptMaterials_.Size(); ++kept) {
            if (keptMaterials_[kept] == sectionMaterials[section]) {
                state = keptStates_[kept];
                break;
            }
        }

        state.flags = SectionFlagsOf(*mesh, sectionStates, section);
        (void)sections.states.TryPushBack(state);
        if (!sectionMaterials[section].IsNull()) {
            materials.AddUser(sectionMaterials[section]);
        }
    }

    // 두 목록에 함께 있는 머티리얼의 사용자가 잠깐이라도 0이 되지 않게 새 것을 센 뒤에 놓는다.
    for (const RenderMaterialId material : keptMaterials_) {
        if (!material.IsNull()) {
            materials.RemoveUser(material);
        }
    }
}

void RenderScene::SetStaticLighting(uint32 row, const RenderStaticLightingDesc& lighting,
                                    const RenderUnbuiltLightmapDesc& unbuilt) noexcept {
    if (!lighting.atlas.IsNull()) {
        lightmapAtlases_->AddUser(lighting.atlas);
        ++lightmapInstanceCount_;
    }

    if (HasLightmap(row)) {
        lightmapAtlases_->RemoveUser(staticLighting_[row].atlas);
        --lightmapInstanceCount_;
    }

    staticLighting_[row] = lighting;
    unbuiltLightmap_[row] = unbuilt;
    staticLightingFrame_[row] = lastFrame_;
}

void RenderScene::ResetSkin(uint32 row) noexcept {
    RowSkin& skin = skins_[row];
    skin.current.Clear();
    skin.previous.Clear();
    skin.currentWeights.Clear();
    skin.previousWeights.Clear();
    skin.poseFrame = 0;
    skin.meshFrame = 0;
}

} // namespace rocks::render
