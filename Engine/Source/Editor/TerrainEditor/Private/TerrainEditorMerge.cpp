#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLayerUse.h"
#include "TerrainEditorLog.h"
#include "TerrainEditorModifiedProxies.h"

#include <Base/Guid.h>
#include <Collision/BodyMaterial.h>
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Meta/TypeSchema.h>
#include <Object/EditChange.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Platform/Clock.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplineSegment.generated.h>
#include <Terrain/Splines/TerrainSplineSegment.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/World/TerrainHeightsArea.h>
#include <Terrain/World/TerrainHeightsChange.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainInfoLayer.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorPropagation.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Collision/TerrainCollisionBuild.h>
#include <TerrainTools/Collision/TerrainCollisionLayer.h>
#include <TerrainTools/Collision/TerrainCollisionSource.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TerrainTools/World/TerrainWorldMerge.h>
#include <TerrainTools/World/TerrainWorldMergeOptions.h>
#include <TerrainTools/World/TerrainWorldRenderData.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 처리기가 거는 병합 종류다(UE Update_All의 높이·weight 몫).
constexpr TerrainMergeKind EditorMergeAllKinds =
    TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;

// T의 생성 스키마에서 도구 이름이 name인 필드 id다(없으면 빈 Guid).
template <typename T>
Guid EditorMergeFieldOf(StringView name) noexcept {
    for (const FieldSchema& schema : GeneratedType<T>::Schema().fields) {
        const Span<const char> tool = EffectiveToolName(schema);
        if (StringView(tool.Data(), tool.Size()) == name) {
            return schema.id;
        }
    }

    return Guid{};
}

// 끄는 동안 갱신으로 예약하는 지형 이동의 병합 종류다(법선만 변환에 달린다 — 5.7절 TN2d4c2).
constexpr TerrainMergeKind EditorMergeMoveKinds = TerrainMergeKind::Heightmap;

// 편집이 규칙 필드를 건드린 모양이다.
enum class EditorMergeTouch : uint8 {
    None,
    Interactive,
    Committed
};

// 항목이 Interactive 변경인지다(묶음 kind가 General이면 항목의 kind — AssetEditing과 같다).
bool EditorMergeInteractive(const EditBatch& batch, const EditItem& item) noexcept {
    const EditChangeKind kind = batch.kind == EditChangeKind::General ? item.kind : batch.kind;
    return HasEditKind(kind, EditChangeKind::Interactive);
}

// 첫 필드가 field인 항목(field가 null이면 모든 항목)을 본다: 없으면 None, Interactive 아닌 항목이
// 있으면 Committed, Interactive뿐이면 Interactive다. 항목 없는 묶음은 모든 필드로 본다.
EditorMergeTouch EditorMergeTouches(const EditBatch& batch, const Guid* field) noexcept {
    if (field == nullptr && batch.items.IsEmpty()) {
        return EditorMergeTouch::Committed;
    }

    EditorMergeTouch touch = EditorMergeTouch::None;
    for (const EditItem& item : batch.items) {
        if (field != nullptr &&
            (item.path.steps.IsEmpty() || !(item.path.steps[0].fieldId == *field))) {
            continue;
        }

        if (!EditorMergeInteractive(batch, item)) {
            return EditorMergeTouch::Committed;
        }

        touch = EditorMergeTouch::Interactive;
    }

    return touch;
}

// 되쓴 필드 가운데 field가 있는지다.
bool EditorMergeUndid(Span<const Guid> fields, const Guid& field) noexcept {
    for (const Guid& candidate : fields) {
        if (candidate == field) {
            return true;
        }
    }

    return false;
}

// 객체가 이미 없어 예약할 것이 없는 오류다(undo가 없앤 객체 — 주인의 editLayers 쪽이 예약한다).
bool EditorMergeGone(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
}

// 처리기가 보는 객체 종류다(Proxy는 주인이 아닌 지형 proxy — region).
enum class EditorMergeObject : uint8 {
    Other,
    EditLayer,
    Terrain,
    Proxy,
    Component,
    // spline component
    Splines,
    // spline의 점과 segment
    SplinePart,
    Scene
};

Result<EditorMergeObject> EditorMergeClassify(World& world, ObjectHandle object) noexcept {
    auto lease = world.Objects().AcquireType(world.Access(), object);
    if (!lease) {
        return Result<EditorMergeObject>::Failure(lease.Error());
    }

    const TypeLease& type = lease.Value();
    if (type.IsA(ObjectTypeIdOf<TerrainEditLayer>())) {
        return Result<EditorMergeObject>::Success(EditorMergeObject::EditLayer);
    }

    if (type.IsA(ObjectTypeIdOf<Terrain>())) {
        return Result<EditorMergeObject>::Success(EditorMergeObject::Terrain);
    }

    if (type.IsA(ObjectTypeIdOf<TerrainProxy>())) {
        return Result<EditorMergeObject>::Success(EditorMergeObject::Proxy);
    }

    if (type.IsA(ObjectTypeIdOf<TerrainComponent>())) {
        return Result<EditorMergeObject>::Success(EditorMergeObject::Component);
    }

    if (type.IsA(ObjectTypeIdOf<TerrainSplinesComponent>())) {
        return Result<EditorMergeObject>::Success(EditorMergeObject::Splines);
    }

    if (type.IsA(ObjectTypeIdOf<TerrainSplinePoint>()) ||
        type.IsA(ObjectTypeIdOf<TerrainSplineSegment>())) {
        return Result<EditorMergeObject>::Success(EditorMergeObject::SplinePart);
    }

    if (type.IsA(ObjectTypeIdOf<SceneComponent>())) {
        return Result<EditorMergeObject>::Success(EditorMergeObject::Scene);
    }

    return Result<EditorMergeObject>::Success(EditorMergeObject::Other);
}

bool EditorMergeContains(Span<const Guid> guids, const Guid& guid) noexcept {
    for (const Guid& entry : guids) {
        if (entry == guid) {
            return true;
        }
    }

    return false;
}

// objects에 object가 있는지다(되살린 proxy 목록 — 짧다).
bool EditorMergeContains(Span<const ObjectHandle> objects, ObjectHandle object) noexcept {
    for (const ObjectHandle candidate : objects) {
        if (candidate == object) {
            return true;
        }
    }

    return false;
}

// 객체를 읽지 못했을 때다. 없어진 객체는 조용히 넘기고(예약할 것이 없다) 그 밖은 Warning이다.
void EditorMergeReadFailed(ObjectHandle object, ErrorCode error) noexcept {
    if (EditorMergeGone(error)) {
        return;
    }

    Log::Warning(
        LogTerrainEditor,
        "Terrain merge could not read edited object {Slot}:{Generation}; its merge was not "
        "requested: {Error}",
        object.slot, object.generation, ErrorCodeName(error));
}

// component가 Terrain의 root면 그 Terrain이고, 아니면(주인 없음·다른 Actor·root 아님) null이다.
// 읽기 실패는 EditorMergeReadFailed 규칙으로 남기고 null이다.
ObjectHandle EditorMergeRootTerrain(World& world, ObjectHandle component) noexcept {
    auto owner = world.With<SceneComponent>(
        component, [](SceneComponent& value) noexcept { return value.GetOwner(); });
    if (!owner) {
        EditorMergeReadFailed(component, owner.Error());
        return ObjectHandle{};
    }

    if (owner.Value().IsNull()) {
        return ObjectHandle{};
    }

    auto ownerKind = EditorMergeClassify(world, owner.Value());
    if (!ownerKind) {
        EditorMergeReadFailed(owner.Value(), ownerKind.Error());
        return ObjectHandle{};
    }

    if (ownerKind.Value() != EditorMergeObject::Terrain) {
        return ObjectHandle{};
    }

    auto root = world.With<Actor>(owner.Value(),
                                  [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        EditorMergeReadFailed(owner.Value(), root.Error());
        return ObjectHandle{};
    }

    return root.Value() == component ? owner.Value() : ObjectHandle{};
}

// edit layer의 outer가 Terrain이면 그 Terrain이고, 아니면(TerrainRegion 등) null이다. 읽기 실패는
// EditorMergeReadFailed 규칙으로 남기고 null이다.
ObjectHandle EditorMergeLayerTerrain(World& world, ObjectHandle layer) noexcept {
    auto outer = world.Objects().GetOuter(world.Access(), layer);
    if (!outer) {
        EditorMergeReadFailed(layer, outer.Error());
        return ObjectHandle{};
    }

    auto outerKind = EditorMergeClassify(world, outer.Value());
    if (!outerKind) {
        EditorMergeReadFailed(outer.Value(), outerKind.Error());
        return ObjectHandle{};
    }

    return outerKind.Value() == EditorMergeObject::Terrain ? outer.Value() : ObjectHandle{};
}

// spline component나 그 점, segment(isPart)가 붙은 Actor다. 읽기 실패는 EditorMergeReadFailed
// 규칙으로 남기고 null이다.
ObjectHandle EditorMergeSplineTerrain(World& world, ObjectHandle object, bool isPart) noexcept {
    ObjectHandle component = object;
    if (isPart) {
        auto outer = world.Objects().GetOuter(world.Access(), object);
        if (!outer) {
            EditorMergeReadFailed(object, outer.Error());
            return ObjectHandle{};
        }

        component = outer.Value();
    }

    auto owner = world.With<TerrainSplinesComponent>(
        component, [](TerrainSplinesComponent& value) noexcept { return value.GetOwner(); });
    if (!owner) {
        EditorMergeReadFailed(component, owner.Error());
        return ObjectHandle{};
    }

    return owner.Value();
}

// 충돌 데이터 재질 테이블에 packages 중 하나가 있는지다(packages가 비면 데이터가 있기만 하면
// 참 — "모름").
bool EditorMergeCollisionUses(const TerrainCollisionData& data,
                              Span<const AssetId> packages) noexcept {
    if (packages.IsEmpty()) {
        return true;
    }

    for (const BodyMaterial& material : data.materials) {
        if (material.source.IsNull()) {
            continue;
        }

        for (const AssetId& package : packages) {
            if (package == material.source) {
                return true;
            }
        }
    }

    return false;
}

bool EditorMergePackageListed(const AssetId& id, Span<const AssetId> packages) noexcept {
    if (id.IsNull()) {
        return false;
    }

    for (const AssetId& package : packages) {
        if (package == id) {
            return true;
        }
    }

    return false;
}

// 충돌 데이터가 요청한 물리 재질(칸 proxy의 기본 물리 재질, 지형 머티리얼이 정한 물리 재질
// outputMaterials, 데이터 칠 layer info의 물리 재질)에
// packages 중 하나가 있는지다. 읽지 못해 엔진 기본으로 대체된 재질은 재질 테이블 source가 비어
// 있어 이것으로 잡는다(그 에셋을 만들거나 고친 경우). layer info를 읽지 못하면 Warning을 남기고
// 그 layer는 건너뛴다.
bool EditorMergeRequestsMaterial(World& world, ObjectHandle proxy,
                                 Span<const AssetId> outputMaterials,
                                 Span<const AssetId> layerInfos, TerrainCollisionSource& collision,
                                 Span<const AssetId> packages) noexcept {
    bool requested = false;
    (void)world.With<TerrainProxy>(proxy, [&](TerrainProxy& value) noexcept {
        requested = EditorMergePackageListed(value.defaultPhysicalMaterial.asset, packages);
    });
    for (const AssetId& material : outputMaterials) {
        requested = requested || EditorMergePackageListed(material, packages);
    }

    if (requested) {
        return true;
    }

    for (const AssetId& layerInfo : layerInfos) {
        TerrainCollisionLayer layer;
        if (auto found = collision.FindLayer(layerInfo, layer); !found) {
            Log::Warning(LogTerrainEditor,
                         "Terrain layer info {Asset} could not be read while checking changed "
                         "physical materials: {Error}",
                         layerInfo, ErrorCodeName(found.Error()));
            continue;
        }

        if (EditorMergePackageListed(layer.physicalMaterial, packages)) {
            return true;
        }
    }

    return false;
}

// 지형 칸의 충돌 짝 가운데 데이터가 packages 물리 재질을 쓰거나 요청한 것이 있는지다(packages가
// 비면 데이터가 있기만 하면 참). 칸 목록을 만들지 못하면 그 오류다.
Result<bool> EditorMergeUsesPhysicalMaterial(World& world, const TerrainInfo& info,
                                             TerrainCollisionSource& collision,
                                             Span<const AssetId> packages) noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info.ComponentsInRowMajorOrder(components); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    Array<AssetId> layerInfos(TerrainAllocator());
    Array<AssetId> outputMaterials(TerrainAllocator());
    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info.ComponentKey(component);
        const ObjectHandle pair =
            key.HasValue() ? info.FindCollisionComponent(*key) : ObjectHandle{};
        if (pair.IsNull()) {
            continue;
        }

        bool hasData = false;
        bool uses = false;
        Result<void> copied = Result<void>::Success();
        (void)world.With<TerrainCollisionComponent>(
            pair, [&](TerrainCollisionComponent& value) noexcept {
                const TerrainCollisionData* data = value.CollisionData();
                hasData = data != nullptr;
                uses = hasData && EditorMergeCollisionUses(*data, packages);
                if (hasData && !uses) {
                    layerInfos.Clear();
                    copied = layerInfos.TryAppend(data->componentLayerInfos.View());
                    outputMaterials.Clear();
                    if (copied) {
                        copied = outputMaterials.TryAppend(data->outputMaterials.View());
                    }
                }
            });
        if (uses) {
            return Result<bool>::Success(true);
        }

        if (!hasData) {
            continue;
        }

        if (!copied) {
            return Result<bool>::Failure(copied.Error());
        }

        if (EditorMergeRequestsMaterial(world, info.ComponentProxy(*key), outputMaterials.View(),
                                        layerInfos.View(), collision, packages)) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

} // namespace

TerrainEditorMerge::TerrainEditorMerge(World& world, editor::TransactionHistory& history,
                                       TerrainPaintLayerSource& paintLayers,
                                       TerrainCollisionSource& collision,
                                       TerrainSplineModulationSource& splineModulation,
                                       TerrainSplineMeshSource& splineMeshes) noexcept
    : world_(world), history_(history), paintLayers_(paintLayers), collision_(collision),
      propagation_(world), componentWatch_(world), groupWatch_(world), patchWatch_(world),
      patchBindings_(world, history), brushBindings_(world, history),
      brushes_(world, history, paintLayers), sockets_(world, splineMeshes),
      splines_(world, splineModulation) {
}

TerrainEditorMerge::~TerrainEditorMerge() {
    Detach();
}

Result<void> TerrainEditorMerge::Attach() noexcept {
    if (observers_ != nullptr) {
        Log::Error(LogTerrainEditor, "Terrain merge processor is already attached");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Guid editLayers = EditorMergeFieldOf<Terrain>(StringView("editLayers"));
    const Guid targetLayers = EditorMergeFieldOf<TerrainProxy>(StringView("targetLayers"));
    const Guid relativeTransform =
        EditorMergeFieldOf<SceneComponent>(StringView("relativeTransform"));
    const Guid splineMesh = EditorMergeFieldOf<TerrainSplinePoint>(StringView("mesh"));
    const Guid splineStart = EditorMergeFieldOf<TerrainSplineSegment>(StringView("start"));
    const Guid splineEnd = EditorMergeFieldOf<TerrainSplineSegment>(StringView("end"));
    if (editLayers == Guid{} || targetLayers == Guid{} || relativeTransform == Guid{} ||
        splineMesh == Guid{} || splineStart == Guid{} || splineEnd == Guid{}) {
        Log::Error(LogTerrainEditor,
                   "Terrain merge processor could not attach: the generated schema has no "
                   "Terrain editLayers or targetLayers, SceneComponent relativeTransform, "
                   "TerrainSplinePoint mesh or TerrainSplineSegment start or end field");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    EditObservers* observers = world_.Objects().GetEditObservers();
    if (observers == nullptr) {
        Log::Error(LogTerrainEditor,
                   "Terrain merge processor could not attach: the world has no edit observer "
                   "list");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto added = observers->Add(*this); !added) {
        Log::Error(LogTerrainEditor, "Terrain merge processor could not watch world edits: {Error}",
                   ErrorCodeName(added.Error()));
        return added;
    }

    if (auto added = history_.AddListener(*this); !added) {
        observers->Remove(*this);
        Log::Error(LogTerrainEditor,
                   "Terrain merge processor could not watch the transaction history: {Error}",
                   ErrorCodeName(added.Error()));
        return added;
    }

    if (auto added = history_.AddClosingListener(*this); !added) {
        history_.RemoveListener(*this);
        observers->Remove(*this);
        Log::Error(LogTerrainEditor,
                   "Terrain merge processor could not watch transaction closing: {Error}",
                   ErrorCodeName(added.Error()));
        return added;
    }

    editLayersField_ = editLayers;
    targetLayersField_ = targetLayers;
    relativeTransformField_ = relativeTransform;
    splineMeshField_ = splineMesh;
    splineStartField_ = splineStart;
    splineEndField_ = splineEnd;
    observers_ = observers;
    componentWatch_.Rebase();
    return Result<void>::Success();
}

void TerrainEditorMerge::Detach() noexcept {
    if (observers_ == nullptr) {
        return;
    }

    history_.RemoveClosingListener(*this);
    history_.RemoveListener(*this);
    observers_->Remove(*this);
    observers_ = nullptr;
    // 다시 달면 처음부터다(뗀 동안 끝난 끌기의 멈춤·기억이 새 끌기를 막지 않게). 남은 예약은
    // 지형 색인에 그대로 있어 다음 처리 지점이 한다.
    skippedSerial_ = 0;
    newRequests_ = false;
    deferredPending_ = false;
    dragStopped_ = false;
    renderedSerial_ = 0;
    restoredSerial_ = 0;
    propagation_.Clear();
    componentWatch_.Clear();
    heightChanges_.Clear();
    groupWatch_.Clear();
    patchWatch_.Clear();
    brushes_.Clear();
    sockets_.Clear();
    splines_.Clear();
}

Result<usize> TerrainEditorMerge::ProcessPending() noexcept {
    if (processing_) {
        Log::Error(LogTerrainEditor,
                   "Terrain merge processing was started again while it was processing");
        return Result<usize>::Failure(ErrorCode::Busy);
    }

    // 방금 옮긴 지형과 패치의 자리를 읽는다(편집은 변환 전파를 프레임까지 미룬다).
    world_.FlushDeferredEditEffects();
    TerrainWorldMergeOptions options;
    options.deferFieldWrites = history_.OpenEditCount() > 0;
    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        newRequests_ = false;
        deferredPending_ = false;
        return Result<usize>::Success(0);
    }

    (void)CheckComponents();
    (void)CheckGroups();
    (void)CheckPatches();
    (void)CheckBrushes();
    // 지형의 위치를 끄는 동안에는 지나가는 자리의 지형에 줄을 남기지 않는다(9.3.1절).
    options.holdGroups = options.deferFieldWrites && !groupWatch_.IsSettled();
    if (options.holdGroups) {
        groupWatch_.RecheckAll();
    }

    ErrorCode first = ErrorCode::None;
    if (splines_.Check()) {
        // 갱신이 바꾼 component의 병합은 아래 목록에 든다.
        processing_ = true;
        if (auto updated = splines_.ProcessAll(); !updated) {
            first = updated.Error();
        }

        processing_ = false;
    }

    // 처리가 색인을 바꿀 수 있으므로 GUID를 먼저 모은다.
    Array<Guid> pending(TerrainAllocator());
    if (auto listed = CollectPending(*subsystem, pending); !listed) {
        return Result<usize>::Failure(listed.Error());
    }

    // 목록을 만든 뒤에 끈다(못 만들면 마커가 남아 다음 통지가 다시 한다). 보통 처리는 미룬 필드
    // 쓰기도 마저 하므로 미룸 마커도 끈다.
    newRequests_ = false;
    if (!options.deferFieldWrites) {
        deferredPending_ = false;
    }

    const uint64 startedAt = platform::MonotonicNanoseconds();
    Array<Guid> groupTerrains(TerrainAllocator());
    options.groupTerrains = &groupTerrains;
    options.missingPatchLevels = &missingPatchLevels_;
    // 받는 쪽이 없으면 병합이 앞의 값과 견주지 않게 한다.
    options.heightChanges = subsystem->OnHeightsChanged().IsBound() ? &heightChanges_ : nullptr;
    const auto process = [&](const Guid& guid) noexcept {
        processing_ = true;
        auto merged = TerrainWorldMerge::Process(world_, guid, paintLayers_, collision_,
                                                 world_.Access(), options);
        processing_ = false;
        if (!merged) {
            first = first == ErrorCode::None ? merged.Error() : first;
            return false;
        }

        if (merged.Value().deferredComponents > 0) {
            deferredPending_ = true;
        }

        return true;
    };
    usize processed = 0;
    for (Guid& guid : pending) {
        if (process(guid)) {
            // 실패한 지형만 남긴다.
            guid = Guid{};
            ++processed;
        }
    }

    // 바뀐 높이에 맞닿은 그룹 지형이다(9.3.1절). 그 병합은 법선만 바꾸므로 한 번이면 끝난다. 앞의
    // 처리에서 순서가 뒤여서 이미 병합한 지형은 예약이 없고, 방금 실패한 지형은 되풀이하지 않는다.
    options.groupTerrains = nullptr;
    for (usize index = 0; index < groupTerrains.Size(); ++index) {
        const Guid& guid = groupTerrains[index];
        if (subsystem->HasMergeRequests(guid) && !EditorMergeContains(pending.View(), guid) &&
            !EditorMergeContains(groupTerrains.View().Slice(0, index), guid)) {
            (void)process(guid);
        }
    }

    // 병합이 실패해도 바뀐 component가 있을 수 있다.
    if (!pending.IsEmpty()) {
        brushes_.NoteMerged();
        Log::Debug(LogTerrainEditor, "Merged {Count} terrains in {Time} microseconds", processed,
                   (platform::MonotonicNanoseconds() - startedAt) / 1'000);
    }

    ProcessRenderData();
    if (first != ErrorCode::None) {
        return Result<usize>::Failure(first);
    }

    return Result<usize>::Success(processed);
}

bool TerrainEditorMerge::CheckComponents() noexcept {
    return componentWatch_.Check(history_.IsOpen() ? &heightChanges_ : nullptr);
}

bool TerrainEditorMerge::HasHeightChanges() noexcept {
    if (heightChanges_.IsEmpty()) {
        return false;
    }

    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem != nullptr && subsystem->OnHeightsChanged().IsBound()) {
        return true;
    }

    heightChanges_.Clear();
    return false;
}

void TerrainEditorMerge::PublishHeightChanges(TerrainHeightsChangeKind kind) noexcept {
    // 받는 쪽이 부른 처리가 모은 것은 다음 때에 알린다.
    const TerrainHeightChanges changes(Move(heightChanges_));
    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    Array<TerrainHeightsArea> areas(TerrainAllocator());
    for (usize index = 0; subsystem != nullptr && index < changes.TerrainCount(); ++index) {
        areas.Clear();
        if (auto listed = changes.AppendAreas(index, areas); !listed) {
            Log::Error(LogTerrainEditor,
                       "Terrain {Terrain} changed areas could not be listed; objects placed on "
                       "them keep their old place: {Error}",
                       changes.TerrainAt(index), ErrorCodeName(listed.Error()));
            continue;
        }

        if (!areas.IsEmpty()) {
            subsystem->OnHeightsChanged().Broadcast(TerrainHeightsChange{
                .terrainGuid = changes.TerrainAt(index), .kind = kind, .areas = areas.View()});
        }
    }
}

void TerrainEditorMerge::PublishOutsideTransaction(TerrainHeightsChangeKind kind) noexcept {
    if (processing_ || history_.IsOpen() || history_.OpenEditCount() > 0 || !HasHeightChanges() ||
        !CanProcessNow("for changed terrain heights")) {
        return;
    }

    auto scope = history_.BeginUnrecorded();
    if (!scope) {
        Log::Debug(LogTerrainEditor,
                   "Changed terrain heights are announced later: an unrecorded edit scope could "
                   "not be opened: {Error}",
                   ErrorCodeName(scope.Error()));
        return;
    }

    PublishHeightChanges(kind);
}

bool TerrainEditorMerge::CheckGroups(bool retryFailed) noexcept {
    return history_.OpenEditCount() == 0 && groupWatch_.Check(retryFailed);
}

bool TerrainEditorMerge::CheckPatches(bool retryFailed) noexcept {
    return (history_.OpenEditCount() == 0 || UpdatesDuringInteractive()) &&
           patchWatch_.Check(retryFailed);
}

bool TerrainEditorMerge::CheckBrushes() noexcept {
    return history_.OpenEditCount() == 0 && brushes_.Check();
}

Result<void> TerrainEditorMerge::CollectPending(const TerrainWorldSubsystem& subsystem,
                                                Array<Guid>& out) noexcept {
    out.Clear();
    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        const TerrainInfo& info = subsystem.InfoAt(index);
        if (!subsystem.HasMergeRequests(info.TerrainGuid())) {
            continue;
        }

        if (auto added = out.TryPushBack(info.TerrainGuid()); !added) {
            Log::Error(LogTerrainEditor,
                       "Terrain merge processing could not list the terrains to merge: {Error}",
                       ErrorCodeName(added.Error()));
            return added;
        }
    }

    return Result<void>::Success();
}

bool TerrainEditorMerge::AnyRenderRequests() const noexcept {
    const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return false;
    }

    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        if (subsystem->HasRenderRequests(subsystem->InfoAt(index).TerrainGuid())) {
            return true;
        }
    }

    return false;
}

void TerrainEditorMerge::ProcessRenderData() noexcept {
    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return;
    }

    // 처리는 새 예약을 만들지 않으므로 먼저 맞춘다. 실패로 되돌린 예약은 번호를 올리지 않아
    // 프레임마다 되풀이하지 않는다.
    renderedSerial_ = subsystem->RenderRequestSerial();
    ++renderProcessCount_;
    processing_ = true;
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const Guid guid = subsystem->InfoAt(index).TerrainGuid();
        if (subsystem->HasRenderRequests(guid)) {
            // 처리가 항목마다 Error를 남긴다.
            (void)TerrainWorldRenderData::Process(world_, guid);
        }
    }

    processing_ = false;
}

void TerrainEditorMerge::OnBeforeEdit(const EditBatch& batch) noexcept {
    (void)batch;
}

void TerrainEditorMerge::OnAfterEdit(const EditBatch& batch) noexcept {
    // 설정 때문에 끄는 동안 갱신을 건너뛴 끌기를 놓는 Commit이면 쓰기가 있는 객체를 본다(쓰기
    // 함수가 마지막 갱신과 같은 값이라 changed가 아니어도 끄는 동안 값이 바뀌었다).
    const bool releasing = skippedSerial_ != 0 && batch.serial == skippedSerial_ &&
                           !HasEditKind(batch.kind, EditChangeKind::Interactive);
    const bool committed = !HasEditKind(batch.kind, EditChangeKind::Interactive);
    for (const EditObjectResult& result : batch.results) {
        const bool edited = releasing ? result.write != EditWriteState::NotWritten : result.changed;
        if (edited) {
            ReserveEdited(result.object, batch, false);
        } else if (committed && result.write != EditWriteState::NotWritten) {
            // 끌기를 놓는 Commit은 마지막 갱신과 같은 값이면 changed가 아니지만, proxy hook은 진행
            // 중 미리보기에서 건너뛴 충돌 값 변경을 여기서 예약한다(4.6절 5 TN3c2 세부).
            NoticeProxyEdit(result.object);
        }

        if (committed && result.write != EditWriteState::NotWritten) {
            NotePropagation(result.object, batch);
        }
    }

    if (releasing) {
        skippedSerial_ = 0;
    }
}

void TerrainEditorMerge::NotePropagation(ObjectHandle object, const EditBatch& batch) noexcept {
    // 읽기 실패는 같은 객체의 병합 예약이 이미 남겼다.
    auto kind = EditorMergeClassify(world_, object);
    if (!kind) {
        return;
    }

    if (kind.Value() == EditorMergeObject::Terrain) {
        if (TerrainEditorPropagation::EditsSharedProperty(batch)) {
            propagation_.MarkShared(object, history_.OpenId());
        }

        return;
    }

    if (kind.Value() == EditorMergeObject::SplinePart) {
        NoteSplineSockets(object, batch);
        return;
    }

    if (kind.Value() != EditorMergeObject::Scene ||
        EditorMergeTouches(batch, &relativeTransformField_) != EditorMergeTouch::Committed) {
        return;
    }

    if (const ObjectHandle terrain = EditorMergeRootTerrain(world_, object); !terrain.IsNull()) {
        propagation_.MarkTransform(terrain, history_.OpenId());
    }
}

void TerrainEditorMerge::NoteSplineSockets(ObjectHandle part, const EditBatch& batch) noexcept {
    const auto touches = [&batch](const Guid& field) noexcept {
        return batch.items.IsEmpty() ||
               EditorMergeTouches(batch, &field) == EditorMergeTouch::Committed;
    };
    const bool isStart = touches(splineStartField_);
    const bool isEnd = touches(splineEndField_);
    if (isStart || isEnd || touches(splineMeshField_)) {
        MarkSplineSockets(part, isStart, isEnd, history_.OpenId());
    }
}

void TerrainEditorMerge::NoteRestoredSplinePart(ObjectHandle part) noexcept {
    MarkSplineSockets(part, true, true, 0);
}

void TerrainEditorMerge::MarkSplineSockets(ObjectHandle part, bool isStart, bool isEnd,
                                           uint64 transaction) noexcept {
    ObjectHandle start;
    ObjectHandle end;
    const auto read =
        world_.With<TerrainSplineSegment>(part, [&](TerrainSplineSegment& segment) noexcept {
            start = segment.start.point.Handle();
            end = segment.end.point.Handle();
        });
    if (!read) {
        // segment가 아니면 점이다.
        sockets_.Mark(part, transaction);
        return;
    }

    sockets_.Mark(isStart ? start : ObjectHandle{}, transaction);
    sockets_.Mark(isEnd ? end : ObjectHandle{}, transaction);
}

void TerrainEditorMerge::OnEditCancelled(const EditBatch& batch) noexcept {
    for (const EditObjectResult& result : batch.results) {
        if (result.cancelled) {
            ReserveEdited(result.object, batch, true);
        }
    }

    if (batch.serial == skippedSerial_) {
        skippedSerial_ = 0;
    }
}

void TerrainEditorMerge::OnUndoApplied(const EditBatch& batch) noexcept {
    for (usize index = 0; index < batch.undo.Size(); ++index) {
        // 되쓰지 못한 객체는 값이 그대로다(results는 undo와 같은 순서).
        if (index < batch.results.Size() &&
            batch.results[index].write == EditWriteState::NotWritten) {
            continue;
        }

        ReserveUndone(batch.undo[index]);
    }
}

void TerrainEditorMerge::ReserveEdited(ObjectHandle object, const EditBatch& batch,
                                       bool cancelled) noexcept {
    auto kind = EditorMergeClassify(world_, object);
    if (!kind) {
        EditorMergeReadFailed(object, kind.Error());
        return;
    }

    // proxy(주인·region)의 충돌 값 편집은 proxy hook이 관찰자보다 먼저 Collision을 예약한다
    // (4.6절 5 TN3c2 세부 — 진행 중 미리보기 제외). 처리 지점이 그 예약을 보게 한다.
    const bool proxy =
        kind.Value() == EditorMergeObject::Terrain || kind.Value() == EditorMergeObject::Proxy;
    if (proxy && (cancelled || !HasEditKind(batch.kind, EditChangeKind::Interactive))) {
        NoticeRequests();
    }

    const Guid* field = nullptr;
    switch (kind.Value()) {
    case EditorMergeObject::Splines:
    case EditorMergeObject::SplinePart: {
        const bool isPart = kind.Value() == EditorMergeObject::SplinePart;
        const EditorMergeTouch spline = EditorMergeTouches(batch, nullptr);
        ReserveSplines(EditorMergeSplineTerrain(world_, object, isPart),
                       !cancelled && spline == EditorMergeTouch::Interactive, batch.serial);
        return;
    }
    case EditorMergeObject::EditLayer:
        break;
    case EditorMergeObject::Terrain: {
        // spline layer가 생겼거나, 칠 layer의 이름이 가리키는 layer info가 바뀌었을 수 있다.
        const EditorMergeTouch layers = EditorMergeTouches(batch, &editLayersField_);
        const EditorMergeTouch targets = EditorMergeTouches(batch, &targetLayersField_);
        if (layers != EditorMergeTouch::None || targets != EditorMergeTouch::None) {
            const bool committed =
                layers == EditorMergeTouch::Committed || targets == EditorMergeTouch::Committed;
            ReserveSplines(object, !cancelled && !committed, batch.serial);
        }

        field = &editLayersField_;
        break;
    }
    case EditorMergeObject::Proxy:
        return;
    case EditorMergeObject::Scene:
        field = &relativeTransformField_;
        break;
    case EditorMergeObject::Component:
    case EditorMergeObject::Other:
        return;
    }

    const EditorMergeTouch touch = EditorMergeTouches(batch, field);
    if (touch == EditorMergeTouch::None) {
        return;
    }

    // 예약할 지형을 먼저 찾는다(지형이 아닌 객체의 끌기는 설정·건너뛴 끌기 기억에 닿지 않는다).
    ObjectHandle terrain = object;
    if (kind.Value() == EditorMergeObject::EditLayer) {
        terrain = EditorMergeLayerTerrain(world_, object);
    } else if (kind.Value() == EditorMergeObject::Scene) {
        terrain = EditorMergeRootTerrain(world_, object);
    }

    if (terrain.IsNull()) {
        return;
    }

    // 끄는 동안 갱신은 설정을 따른다(취소는 되돌린 값이라 늘 전체다).
    const bool dragging = !cancelled && touch == EditorMergeTouch::Interactive;
    if (dragging && !ReservesInteractive(batch.serial)) {
        return;
    }

    const bool moving = kind.Value() == EditorMergeObject::Scene && dragging;
    ReserveTerrain(terrain, moving ? EditorMergeMoveKinds : EditorMergeAllKinds);
}

void TerrainEditorMerge::ReserveSplines(ObjectHandle terrain, bool dragging,
                                        uint64 serial) noexcept {
    if (terrain.IsNull() || (dragging && !ReservesInteractive(serial))) {
        return;
    }

    auto guid = world_.With<TerrainProxy>(
        terrain, [](TerrainProxy& proxy) noexcept { return proxy.terrainGuid; });
    if (!guid) {
        EditorMergeReadFailed(terrain, guid.Error());
        return;
    }

    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    // 색인에 없는 지형은 등록될 때 색인이 요청한다.
    if (subsystem != nullptr && subsystem->RequestSplineUpdate(guid.Value()) && splines_.Check()) {
        newRequests_ = true;
    }
}

bool TerrainEditorMerge::ReservesInteractive(uint64 serial) noexcept {
    if (UpdatesDuringInteractive()) {
        return true;
    }

    skippedSerial_ = serial;
    return false;
}

bool TerrainEditorMerge::UpdatesDuringInteractive() const noexcept {
    const config::ConfigContext* context = world_.Settings();
    if (context == nullptr) {
        return false;
    }

    const auto* settings = static_cast<const TerrainSettings*>(
        context->FindSettings(GeneratedType<TerrainSettings>::Id()));
    return settings != nullptr && settings->updateEditLayersDuringInteractiveChanges;
}

void TerrainEditorMerge::ReserveUndone(const UndoEvent& undo) noexcept {
    const ObjectHandle object = undo.object;
    auto kind = EditorMergeClassify(world_, object);
    if (!kind) {
        EditorMergeReadFailed(object, kind.Error());
        return;
    }

    switch (kind.Value()) {
    case EditorMergeObject::EditLayer: {
        const ObjectHandle terrain = EditorMergeLayerTerrain(world_, object);
        if (!terrain.IsNull()) {
            ReserveTerrain(terrain, EditorMergeAllKinds);
        }

        return;
    }
    case EditorMergeObject::Terrain:
        ReserveTerrain(object, EditorMergeAllKinds);
        ReserveSplines(object, false, 0);
        return;
    case EditorMergeObject::Splines:
        sockets_.MarkComponent(object);
        ReserveSplines(EditorMergeSplineTerrain(world_, object, false), false, 0);
        return;
    case EditorMergeObject::SplinePart:
        NoteRestoredSplinePart(object);
        ReserveSplines(EditorMergeSplineTerrain(world_, object, true), false, 0);
        return;
    case EditorMergeObject::Proxy:
        // region undo는 병합하지 않는다. 충돌 값을 되쓰면 AfterUndo가 이미 예약했다(TN3c2).
        NoticeRequests();
        return;
    case EditorMergeObject::Component:
        ReserveComponent(object);
        return;
    case EditorMergeObject::Scene:
        if (EditorMergeUndid(undo.fields, relativeTransformField_)) {
            const ObjectHandle terrain = EditorMergeRootTerrain(world_, object);
            if (!terrain.IsNull()) {
                ReserveTerrain(terrain, EditorMergeAllKinds);
            }
        }

        return;
    case EditorMergeObject::Other:
        return;
    }
}

void TerrainEditorMerge::ReserveRevived(Span<const ObjectHandle> revived) noexcept {
    // 객체마다 형을 한 번 읽는다. 지형 proxy는 지형 전체를 예약하고(proxy마다 — 같은 지형의
    // 주인·region이 함께 되살면 두 번이지만 예약은 멱등이다), component는 모아 두었다가 그 proxy가
    // 함께 되살지 않았을 때만 예약한다. 목록을 만들지 못하면(할당 실패) component를 모두 따로
    // 예약한다(결과는 같고 처리만 늘어난다).
    Array<ObjectHandle> proxies(TerrainAllocator());
    Array<ObjectHandle> components(TerrainAllocator());
    bool proxiesListed = true;
    for (const ObjectHandle object : revived) {
        auto kind = EditorMergeClassify(world_, object);
        if (!kind) {
            EditorMergeReadFailed(object, kind.Error());
            continue;
        }

        switch (kind.Value()) {
        case EditorMergeObject::Terrain:
        case EditorMergeObject::Proxy:
            ReserveTerrain(object, EditorMergeAllKinds);
            ReserveSplines(object, false, 0);
            sockets_.MarkComponent(TerrainSplinesComponent::Find(world_, object));
            proxiesListed = proxiesListed && proxies.TryPushBack(object).IsOk();
            break;
        case EditorMergeObject::Component:
            if (!components.TryPushBack(object)) {
                ReserveComponent(object);
            }

            break;
        case EditorMergeObject::Splines:
            sockets_.MarkComponent(object);
            ReserveSplines(EditorMergeSplineTerrain(world_, object, false), false, 0);
            break;
        case EditorMergeObject::SplinePart:
            NoteRestoredSplinePart(object);
            ReserveSplines(EditorMergeSplineTerrain(world_, object, true), false, 0);
            break;
        case EditorMergeObject::EditLayer:
        case EditorMergeObject::Scene:
        case EditorMergeObject::Other:
            break;
        }
    }

    for (const ObjectHandle component : components) {
        if (proxiesListed) {
            auto owner = world_.With<TerrainComponent>(
                component, [](TerrainComponent& value) noexcept { return value.GetOwner(); });
            if (!owner) {
                EditorMergeReadFailed(component, owner.Error());
                continue;
            }

            if (EditorMergeContains(proxies.View(), owner.Value())) {
                continue;
            }
        }

        ReserveComponent(component);
    }
}

void TerrainEditorMerge::ReserveTerrain(ObjectHandle terrain, TerrainMergeKind kinds) noexcept {
    auto guid = world_.With<TerrainProxy>(
        terrain, [](TerrainProxy& proxy) noexcept { return proxy.terrainGuid; });
    if (!guid) {
        EditorMergeReadFailed(terrain, guid.Error());
        return;
    }

    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} merge was not requested: the world has no terrain index",
                     guid.Value());
        return;
    }

    if (auto requested = subsystem->RequestFullMerge(guid.Value(), kinds); !requested) {
        Log::Warning(LogTerrainEditor, "Terrain {Terrain} merge could not be requested: {Error}",
                     guid.Value(), ErrorCodeName(requested.Error()));
        return;
    }

    newRequests_ = true;
}

void TerrainEditorMerge::ReserveComponent(ObjectHandle component) noexcept {
    auto owner = world_.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.GetOwner(); });
    if (!owner) {
        EditorMergeReadFailed(component, owner.Error());
        return;
    }

    auto guid = world_.With<TerrainProxy>(
        owner.Value(), [](TerrainProxy& proxy) noexcept { return proxy.terrainGuid; });
    if (!guid) {
        EditorMergeReadFailed(owner.Value(), guid.Error());
        return;
    }

    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} component merge was not requested: the world has no "
                     "terrain index",
                     guid.Value());
        return;
    }

    if (auto requested = subsystem->RequestMerge(guid.Value(), component, EditorMergeAllKinds);
        !requested) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} component merge could not be requested: {Error}",
                     guid.Value(), ErrorCodeName(requested.Error()));
        return;
    }

    newRequests_ = true;
}

void TerrainEditorMerge::ReservePaintLayersChanged(Span<const AssetId> packages) noexcept {
    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return;
    }

    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const TerrainInfo& info = subsystem->InfoAt(index);
        auto uses = TerrainEditorUsesLayerInfo(world_, info, packages);
        if (!uses) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} could not be checked for changed layer infos: {Error}",
                         info.TerrainGuid(), ErrorCodeName(uses.Error()));
            continue;
        }

        if (!uses.Value()) {
            continue;
        }

        // 이름과 변조가 바뀌었을 수 있다. 방금 읽은 색인이라 지형이 있다.
        (void)subsystem->RequestSplineUpdate(info.TerrainGuid());
        if (auto requested =
                subsystem->RequestFullMerge(info.TerrainGuid(), TerrainMergeKind::Weightmap);
            !requested) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} weight merge for changed layer infos could not be "
                         "requested: {Error}",
                         info.TerrainGuid(), ErrorCodeName(requested.Error()));
            continue;
        }

        newRequests_ = true;
    }
}

void TerrainEditorMerge::ReservePhysicalMaterialsChanged(Span<const AssetId> packages) noexcept {
    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return;
    }

    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const TerrainInfo& info = subsystem->InfoAt(index);
        auto uses = EditorMergeUsesPhysicalMaterial(world_, info, collision_, packages);
        if (!uses) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} collision could not be checked for changed physical "
                         "materials: {Error}",
                         info.TerrainGuid(), ErrorCodeName(uses.Error()));
            continue;
        }

        if (!uses.Value()) {
            continue;
        }

        if (auto requested =
                subsystem->RequestFullMerge(info.TerrainGuid(), TerrainMergeKind::Collision);
            !requested) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} collision rebuild for changed physical materials could "
                         "not be requested: {Error}",
                         info.TerrainGuid(), ErrorCodeName(requested.Error()));
            continue;
        }

        newRequests_ = true;
    }
}

void TerrainEditorMerge::NoticeRequests() noexcept {
    if (AnyRequests()) {
        newRequests_ = true;
    }
}

void TerrainEditorMerge::NoticeProxyEdit(ObjectHandle object) noexcept {
    auto kind = EditorMergeClassify(world_, object);
    if (!kind) {
        EditorMergeReadFailed(object, kind.Error());
        return;
    }

    if (kind.Value() == EditorMergeObject::Terrain || kind.Value() == EditorMergeObject::Proxy) {
        NoticeRequests();
    }
}

bool TerrainEditorMerge::AnyRequests() const noexcept {
    const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return false;
    }

    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        if (subsystem->HasMergeRequests(subsystem->InfoAt(index).TerrainGuid())) {
            return true;
        }
    }

    return false;
}

bool TerrainEditorMerge::CanProcessNow(const char* where) const noexcept {
    if (history_.OpenEditCount() > 0) {
        Log::Debug(LogTerrainEditor,
                   "Terrain merge processing {Where} was left for later: an interactive edit is "
                   "open",
                   StringView(where));
        return false;
    }

    if (auto entry = world_.Objects().CheckEditEntry(world_.Access()); !entry) {
        Log::Debug(LogTerrainEditor,
                   "Terrain merge processing {Where} was left for later: edits are refused now: "
                   "{Error}",
                   StringView(where), ErrorCodeName(entry.Error()));
        return false;
    }

    return true;
}

void TerrainEditorMerge::OnTransactionEvent(const editor::TransactionEvent& event) noexcept {
    switch (event.kind) {
    case editor::TransactionEventKind::UndoApplied:
    case editor::TransactionEventKind::RedoApplied:
    case editor::TransactionEventKind::Canceled:
    case editor::TransactionEventKind::Finalized:
        break;
    default:
        return;
    }

    MergeAfterTransaction(event);
    // 값이나 구조를 되돌린 적용만 contentChanged다.
    PublishOutsideTransaction(event.contentChanged ? TerrainHeightsChangeKind::Restored
                                                   : TerrainHeightsChangeKind::Unrecorded);
}

void TerrainEditorMerge::MergeAfterTransaction(const editor::TransactionEvent& event) noexcept {
    if (event.kind == editor::TransactionEventKind::Canceled) {
        // 그 Transaction의 주인 값이 되돌아가 region에 쓸 것이 없다.
        propagation_.ClearTransaction(event.id);
        sockets_.ClearTransaction(event.id);
    }

    world_.FlushDeferredEditEffects();
    // 붙일 패치는 닫히기 직전(OnTransactionClosing)에만 붙인다. 그 뒤에 남은 것은 뒤이은
    // Transaction의 것이 아니다.
    patchBindings_.ForgetWaiting();

    if (!event.revived.IsEmpty()) {
        ReserveRevived(event.revived);
    }

    // 값 사각형의 단계(TerrainRectChangeStep)는 관찰자를 지나지 않고 예약한다. 값을 바꾸지 않은
    // 빈 닫기에서는 실패해 남은 예약을 다시 하지 않는다.
    if (CheckComponents() || splines_.Check() || (event.contentChanged && AnyRequests())) {
        newRequests_ = true;
    }

    if (CheckGroups()) {
        newRequests_ = true;
    }

    if (CheckPatches()) {
        newRequests_ = true;
    }

    if (CheckBrushes()) {
        newRequests_ = true;
    }

    // 재저장 목록은 병합 처리 여부와 상관없이 비운다(처리 구간을 열었으면 닫기 전에 — 통지가
    // 하나로 모인다).
    constexpr const char* where = "after an undo, redo, cancel or transaction end";
    if (!newRequests_ || processing_ || !CanProcessNow(where)) {
        MarkModifiedProxies();
        return;
    }

    auto scope = history_.BeginUnrecorded();
    if (!scope) {
        Log::Warning(LogTerrainEditor,
                     "Terrain merge processing {Where} was left for later: an unrecorded edit "
                     "scope could not be opened: {Error}",
                     StringView(where), ErrorCodeName(scope.Error()));
        MarkModifiedProxies();
        return;
    }

    ProcessAt(where);
    MarkModifiedProxies();
}

void TerrainEditorMerge::OnTransactionClosing(editor::TransactionHistory& history,
                                              uint64 id) noexcept {
    (void)history;
    if (processing_) {
        return;
    }

    MergeBeforeClosing(id);
    // 받는 쪽이 고친 것도 이 Transaction에 든다. 끄는 도중이면 모은 것을 둔다.
    if (HasHeightChanges() && CanProcessNow("for changed terrain heights")) {
        PublishHeightChanges(TerrainHeightsChangeKind::Edited);
    }
}

void TerrainEditorMerge::MergeBeforeClosing(uint64 id) noexcept {
    constexpr const char* where = "at transaction closing";

    // 아래 검사들이 이 Transaction이 옮긴 자리를 본다.
    world_.FlushDeferredEditEffects();
    // 병합할 수 없는 때(끄는 중)에도 한다. 나중에 다시 할 자리가 없다(15.7절).
    patchBindings_.PlaceCreated();
    patchBindings_.BindWaiting();
    brushBindings_.PlaceCreated();

    // 전파가 만든 예약을 아래 병합이 함께 처리한다. Transaction 밖 편집의 표시는 Tick이 쓴다(여기서
    // 쓰면 이 Transaction의 undo가 region만 되돌린다).
    if (propagation_.AnyOf(id) && CanProcessNow(where)) {
        propagation_.FlushTransaction(id);
    }

    // 연결이 바뀌면 spline layer 갱신이 요청되므로 그 검사보다 먼저다.
    if (sockets_.AnyOf(id) && CanProcessNow(where)) {
        sockets_.FlushTransaction(id);
    }

    if (CheckComponents()) {
        newRequests_ = true;
    }

    if (CheckGroups()) {
        newRequests_ = true;
    }

    if (CheckPatches()) {
        newRequests_ = true;
    }

    if (CheckBrushes()) {
        newRequests_ = true;
    }

    const bool updatesSplines = splines_.Check();
    if (!updatesSplines && !AnyRequests()) {
        // 앞서 실패해 남은 렌더 예약을 다시 한다.
        if (AnyRenderRequests()) {
            ProcessRenderData();
        }

        return;
    }

    if (!CanProcessNow(where)) {
        return;
    }

    ProcessAt(where);
}

void TerrainEditorMerge::Tick() noexcept {
    if (observers_ == nullptr || processing_) {
        return;
    }

    TickMerge();
    PublishOutsideTransaction(TerrainHeightsChangeKind::Unrecorded);
    if (brushes_.Advance()) {
        newRequests_ = true;
    }

    // 병합할 것이 없어도(레벨 열기·component 추가와 제거) 렌더 자료는 만들어야 한다.
    const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem != nullptr && subsystem->RenderRequestSerial() != renderedSerial_) {
        ProcessRenderData();
    }
}

void TerrainEditorMerge::TickMerge() noexcept {
    world_.FlushDeferredEditEffects();
    if (history_.OpenEditCount() > 0) {
        // 패치는 관찰자가 보지 않으므로 여기서 본다.
        if (!dragStopped_ && CheckPatches()) {
            newRequests_ = true;
        }

        if (!newRequests_ || dragStopped_) {
            return;
        }

        // 관찰자 콜백 안처럼 Registry 묶음이 진행 중이면 다음 프레임에 한다.
        if (auto entry = world_.Objects().CheckEditEntry(world_.Access(), true); !entry) {
            Log::Debug(LogTerrainEditor,
                       "Terrain merge processing during an interactive edit was left for the "
                       "next frame: edits are refused now: {Error}",
                       ErrorCodeName(entry.Error()));
            return;
        }

        if (auto merged = ProcessPending(); !merged) {
            // 실패로 남은 예약은 놓은 뒤 처리 지점이 한 번 다시 한다(Transaction 없이 끈 경우는
            // 닫기 지점이 없어 끄는 상태가 끝난 첫 Tick이다).
            dragStopped_ = true;
            newRequests_ = true;
            Log::Warning(LogTerrainEditor,
                         "Terrain merge processing during an interactive edit failed and stops "
                         "until the edit ends; the requests stay for the release: {Error}",
                         ErrorCodeName(merged.Error()));
        }

        return;
    }

    dragStopped_ = false;
    if (history_.IsOpen()) {
        return;
    }

    if (CheckComponents()) {
        newRequests_ = true;
    }

    if (CheckGroups()) {
        newRequests_ = true;
    }

    if (CheckPatches()) {
        newRequests_ = true;
    }

    if (CheckBrushes()) {
        newRequests_ = true;
    }

    if (splines_.Check()) {
        newRequests_ = true;
    }

    // 끝내지 못하고 저장한 병합이 레벨을 연 뒤에 되살아났다(5.4절).
    if (const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
        subsystem != nullptr && subsystem->RestoredMergeSerial() != restoredSerial_) {
        restoredSerial_ = subsystem->RestoredMergeSerial();
        newRequests_ = true;
    }

    if (!newRequests_ && !deferredPending_ && !propagation_.Any() && !sockets_.Any()) {
        return;
    }

    constexpr const char* where = "at a frame";
    if (!CanProcessNow(where)) {
        return;
    }

    auto scope = history_.BeginUnrecorded();
    if (!scope) {
        Log::Debug(LogTerrainEditor,
                   "Terrain merge processing {Where} was left for the next frame: an unrecorded "
                   "edit scope could not be opened: {Error}",
                   StringView(where), ErrorCodeName(scope.Error()));
        return;
    }

    propagation_.FlushAll();
    sockets_.FlushAll();
    // 실패로 남은 예약은 프레임마다 되풀이하지 않는다(목록을 못 만든 실패 포함 — 다음 조작·닫기·
    // 저장 전이 다시 한다).
    if (!ProcessAt(where)) {
        newRequests_ = false;
        deferredPending_ = false;
    }

    // spline layer의 갱신은 기록 없이 편집 소스를 바꾼다.
    MarkModifiedProxies();
}

void TerrainEditorMerge::ProcessBeforeSave() noexcept {
    ProcessSaving(true);
}

void TerrainEditorMerge::ProcessCollisionBeforeSave() noexcept {
    const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    bool isRequested = false;
    for (usize index = 0; subsystem != nullptr && index < subsystem->InfoCount(); ++index) {
        isRequested =
            isRequested || subsystem->HasMergeRequests(subsystem->InfoAt(index).TerrainGuid(),
                                                       TerrainMergeKind::Collision);
    }

    if (isRequested) {
        ProcessSaving(false);
    }
}

void TerrainEditorMerge::ProcessSaving(bool retriesFailed) noexcept {
    if (observers_ == nullptr) {
        return;
    }

    auto scope = history_.BeginUnrecorded();
    if (!scope) {
        Log::Error(LogTerrainEditor,
                   "Terrain merge before saving could not run: an unrecorded edit scope could not "
                   "be opened; the level is saved without it: {Error}",
                   ErrorCodeName(scope.Error()));
        return;
    }

    if (retriesFailed) {
        propagation_.FlushAll();
        sockets_.FlushAll();
        splines_.Retry();
        patchBindings_.ReportProblems();
        brushBindings_.ReportProblems();
        (void)CheckGroups(true);
        (void)CheckPatches(true);
    }

    if (auto merged = ProcessPending(); !merged) {
        Log::Error(LogTerrainEditor,
                   "Terrain merge before saving failed; the level is saved without it and the "
                   "requests stay for the next processing point: {Error}",
                   ErrorCodeName(merged.Error()));
    }

    // 위에 놓인 것이 새 높이로 저장되게 한다.
    if (HasHeightChanges()) {
        PublishHeightChanges(TerrainHeightsChangeKind::Unrecorded);
    }

    MarkModifiedProxies();
}

Result<void> TerrainEditorMerge::FinishSplineUpdate(const Guid& terrainGuid) noexcept {
    const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr ||
        (subsystem->SplineRequest(terrainGuid) == 0 && !sockets_.AnyIn(terrainGuid))) {
        return Result<void>::Success();
    }

    auto scope = history_.BeginUnrecorded();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    sockets_.FlushAll();
    splines_.Retry();
    auto merged = ProcessPending();
    MarkModifiedProxies();
    // 다른 지형의 실패와 병합의 실패는 이 지형의 spline layer와 상관없다(로그가 있다).
    if (subsystem->SplineRequest(terrainGuid) == 0) {
        return Result<void>::Success();
    }

    return Result<void>::Failure(merged ? ErrorCode::DependencyFailed : merged.Error());
}

void TerrainEditorMerge::CheckOpenedTerrains() noexcept {
    if (observers_ == nullptr) {
        return;
    }

    if (processing_) {
        Log::Debug(LogTerrainEditor, "Terrains were not checked at level open: merging is running");
        return;
    }

    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return;
    }

    // 들어온 지형은 기준만 적고, 이미 있던 지형에서 없어진 칸은 놓치지 않는다.
    if (CheckComponents()) {
        newRequests_ = true;
    }

    if (history_.IsOpen()) {
        Log::Debug(LogTerrainEditor,
                   "Terrains were not checked at level open: a transaction is open");
        return;
    }

    // 묶음 열기가 색인을 정리할 수 있으므로(PruneGone) GUID를 먼저 모은다.
    Array<Guid> terrains(TerrainAllocator());
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        if (auto added = terrains.TryPushBack(subsystem->InfoAt(index).TerrainGuid()); !added) {
            Log::Warning(LogTerrainEditor,
                         "Terrains could not be listed for the level open check: {Error}",
                         ErrorCodeName(added.Error()));
            return;
        }
    }

    // 저장된 남은 병합은 아래 검사가 처리한다. 위에서 돌아갔으면 다음 Tick이 처리한다.
    restoredSerial_ = subsystem->RestoredMergeSerial();
    bool reconciled = false;
    for (const Guid& guid : terrains) {
        if (CheckOpenedTerrain(*subsystem, guid)) {
            reconciled = true;
        }
    }

    if (!reconciled) {
        return;
    }

    // MarkPackages는 revision을 올리지 않는다 — 구간을 닫을 때 한 번 통지한다.
    history_.NoteUnrecorded();
    if (auto merged = ProcessPending(); !merged) {
        // 직접 예약은 새 예약 마커를 켜지 않으므로 켜서 다음 Tick이 한 번 다시 하게 한다.
        newRequests_ = true;
        Log::Warning(LogTerrainEditor,
                     "Terrain merge after the level open check failed; the requests stay for the "
                     "next processing point: {Error}",
                     ErrorCodeName(merged.Error()));
    }
}

bool TerrainEditorMerge::CheckOpenedTerrain(TerrainWorldSubsystem& subsystem,
                                            const Guid& terrainGuid) noexcept {
    const TerrainInfo* info = subsystem.FindInfo(terrainGuid);
    if (info == nullptr) {
        return false;
    }

    // 로그 이름은 주인 Actor 이름이고, 주인이 없거나 읽지 못하면 GUID 표기다.
    String name(TerrainAllocator());
    const ObjectHandle owner = info->Owner();
    if (owner.IsNull() || !world_.Objects().GetName(world_.Access(), owner, name)) {
        auto formatted = TryFormat(TerrainAllocator(), "{}", terrainGuid);
        if (formatted) {
            name = Move(formatted.Value());
        } else {
            name.Clear();
        }
    }

    // 편집 데이터를 열지 못한 지형은 병합도 할 수 없으므로 충돌 짝을 고치지 않는다(지형을 건너뛴
    // Warning이 이미 남았다).
    const OpenedReconcile reconciled = ReconcileOpenedTerrain(subsystem, terrainGuid, name.View());
    if (reconciled == OpenedReconcile::Skipped) {
        return false;
    }

    const bool names = CheckOpenedLayerNames(subsystem, terrainGuid);
    const bool collision = CheckOpenedCollision(subsystem, terrainGuid, name.View());
    return reconciled == OpenedReconcile::Reconciled || names || collision;
}

bool TerrainEditorMerge::CheckOpenedLayerNames(TerrainWorldSubsystem& subsystem,
                                               const Guid& terrainGuid) noexcept {
    const TerrainInfo* info = subsystem.FindInfo(terrainGuid);
    if (info == nullptr) {
        return false;
    }

    auto stale = TerrainEditorHasStaleLayerNames(world_, *info, paintLayers_);
    Result<void> requested = Result<void>::Success();
    if (!stale) {
        requested = Result<void>::Failure(stale.Error());
    } else if (!stale.Value()) {
        return false;
    } else {
        // 이름이 다르면 weight 병합이 배치를 다시 쓴다(패키지도 그 쓰기가 dirty로 만든다).
        requested = subsystem.RequestFullMerge(terrainGuid, TerrainMergeKind::Weightmap);
    }

    if (!requested) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} paint layer names were not updated at level open: {Error}",
                     terrainGuid, ErrorCodeName(requested.Error()));
        return false;
    }

    return true;
}

TerrainEditorMerge::OpenedReconcile
TerrainEditorMerge::ReconcileOpenedTerrain(TerrainWorldSubsystem& subsystem,
                                           const Guid& terrainGuid, StringView name) noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    {
        TerrainDiscardChangeSink discard;
        auto edit = TerrainWorldEdit::Open(world_, terrainGuid, discard);
        if (!edit) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} was not checked at level open: {Error}", terrainGuid,
                         ErrorCodeName(edit.Error()));
            return OpenedReconcile::Skipped;
        }

        // 맞추기 전에 패키지 목록 자리를 잡는다(맞춘 뒤에 못 만들면 dirty를 잃는다).
        if (auto reserved = components.TryReserve(edit.Value().ComponentCount()); !reserved) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} was not checked at level open: {Error}", terrainGuid,
                         ErrorCodeName(reserved.Error()));
            return OpenedReconcile::Skipped;
        }

        for (usize index = 0; index < edit.Value().ComponentCount(); ++index) {
            // 자리를 잡았으므로 실패하지 않는다.
            (void)components.TryPushBack(edit.Value().ComponentAt(index));
        }

        auto reconciled = edit.Value().Data().ReconcileSharedVertices(name);
        if (!reconciled) {
            // 이미 맞춘 평면은 남는다 — 바뀌었을 수 있으므로 맞춘 지형처럼 다룬다.
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} shared vertices could not be fully reconciled at level "
                         "open; the reconciled part is kept: {Error}",
                         terrainGuid, ErrorCodeName(reconciled.Error()));
        } else if (reconciled.Value() == 0) {
            if (!subsystem.HasMergeRequests(terrainGuid)) {
                return OpenedReconcile::Kept;
            }

            // 병합을 끝내지 못하고 저장한 지형이다(5.4절). 되살아난 예약만 처리하고, 그 결과가
            // 저장되게 한다.
            history_.MarkPackages(components.View());
            return OpenedReconcile::Reconciled;
        }
    }

    // 맞춤은 편집 소스를 직접 고쳐 Registry 편집이 아니다 — 패키지를 따로 둔다.
    history_.MarkPackages(components.View());
    if (auto requested = subsystem.RequestFullMerge(terrainGuid, EditorMergeAllKinds); !requested) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} reconciled at level open could not request its merge: "
                     "{Error}",
                     terrainGuid, ErrorCodeName(requested.Error()));
    }

    return OpenedReconcile::Reconciled;
}

bool TerrainEditorMerge::CheckOpenedCollision(TerrainWorldSubsystem& subsystem,
                                              const Guid& terrainGuid, StringView name) noexcept {
    const TerrainInfo* info = subsystem.FindInfo(terrainGuid);
    if (info == nullptr) {
        return false;
    }

    // 짝을 만들고 없애면 칸 테이블이 바뀌므로 목록을 먼저 복사한다. 패키지 목록 자리도 바꾸기 전에
    // 잡는다(component마다 하나, 없앤 충돌 component마다 하나).
    Array<ObjectHandle> components(TerrainAllocator());
    Array<ObjectHandle> attached(TerrainAllocator());
    Array<ObjectHandle> changed(TerrainAllocator());
    auto texels =
        TerrainComponentTexels::Create(info->SubsectionSizeQuads(), info->NumSubsections());
    ErrorCode failure = ErrorCode::None;
    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        failure = listed.Error();
    } else if (auto found = OpenedCollisionComponents(*info, attached); !found) {
        failure = found.Error();
    } else if (auto reserved = changed.TryReserve(components.Size() + attached.Size()); !reserved) {
        failure = reserved.Error();
    } else if (!texels) {
        failure = texels.Error();
    }

    if (failure != ErrorCode::None) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain} collision was not checked at level open: {Error}",
                     terrainGuid, ErrorCodeName(failure));
        return false;
    }

    // 버릴 충돌 component(색인 밖·짝만 남음·다른 proxy 칸)를 없앤다(UE 다시 만들기가 proxy의
    // 충돌 component를 모두 버리고 render component마다 새로 만드는 것과 같은 결과다). 짝을 잃은
    // 칸은 아래에서 새 짝을 얻는다(파괴 대기 짝의 칸은 새 짝이 넘겨받는다 — 4.6절 1).
    usize removed = 0;
    for (const ObjectHandle pair : attached) {
        auto owner = world_.With<Component>(
            pair, [](Component& value) noexcept { return value.GetOwner(); });
        if (owner && !OpenedCollisionDiscarded(*info, pair, owner.Value())) {
            continue;
        }

        auto destroyed =
            owner ? world_.DestroyComponent(pair) : Result<void>::Failure(owner.Error());
        if (!destroyed) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} collision component (slot {Slot}) without a matching "
                         "terrain component could not be removed at level open: {Error}",
                         name, pair.slot, ErrorCodeName(destroyed.Error()));
            continue;
        }

        ++removed;
        (void)changed.TryPushBack(owner.Value());
    }

    if (removed > 0) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain}: {Count} collision components without a matching terrain "
                     "component are removed at level open",
                     name, removed);
    }

    usize created = 0;
    Optional<IntVec2> firstCreated;
    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info->ComponentKey(component);
        if (!key.HasValue()) {
            continue;
        }

        const ObjectHandle proxy = info->ComponentProxy(*key);
        const ObjectHandle pair = info->FindCollisionComponent(*key);
        auto pairState = pair.IsNull()
                             ? Result<ComponentState>::Success(ComponentState::Constructed)
                             : world_.GetComponentState(pair);
        bool reserve = false;
        if (pair.IsNull() || (pairState && pairState.Value() == ComponentState::PendingDestroy)) {
            auto added = AddOpenedCollisionPair(*info, *key, proxy, component);
            if (!added) {
                Log::Warning(LogTerrainEditor,
                             "Terrain {Terrain} collision component at component ({X}, {Y}) was "
                             "missing and could not be created at level open: {Error}",
                             name, key->x, key->y, ErrorCodeName(added.Error()));
                continue;
            }

            if (!firstCreated.HasValue()) {
                firstCreated = key;
            }

            ++created;
            reserve = true;
        } else {
            auto stale = OpenedCollisionStale(pair, component, proxy, texels.Value());
            if (!stale) {
                Log::Warning(LogTerrainEditor,
                             "Terrain {Terrain} collision at component ({X}, {Y}) was not checked "
                             "at level open: {Error}",
                             name, key->x, key->y, ErrorCodeName(stale.Error()));
                continue;
            }

            reserve = stale.Value();
        }

        if (!reserve) {
            continue;
        }

        // 자리를 잡았으므로 넣기는 실패하지 않는다. 만든 짝은 예약이 실패해도 바뀐 것이다.
        (void)changed.TryPushBack(component);
        if (auto requested =
                subsystem.RequestMerge(terrainGuid, component, TerrainMergeKind::Collision);
            !requested) {
            Log::Warning(LogTerrainEditor,
                         "Terrain {Terrain} collision rebuild at component ({X}, {Y}) could not be "
                         "requested at level open: {Error}",
                         name, key->x, key->y, ErrorCodeName(requested.Error()));
        }
    }

    if (created > 0) {
        Log::Warning(LogTerrainEditor,
                     "Terrain {Terrain}: {Count} collision components were missing and are created "
                     "at level open (first at component ({X}, {Y}))",
                     name, created, firstCreated->x, firstCreated->y);
    }

    if (changed.IsEmpty()) {
        return false;
    }

    // 충돌 데이터·짝은 레벨 행에 저장된다 — 다음 저장에 새 값이 들어가게 패키지를 따로 둔다.
    history_.MarkPackages(changed.View());
    return true;
}

Result<bool>
TerrainEditorMerge::OpenedCollisionStale(ObjectHandle pair, ObjectHandle component,
                                         ObjectHandle proxy,
                                         const TerrainComponentTexels& texels) noexcept {
    auto mips = world_.With<TerrainProxy>(proxy, [](TerrainProxy& value) noexcept {
        return IntVec2{value.collisionMipLevel, value.simpleCollisionMipLevel};
    });
    if (!mips) {
        return Result<bool>::Failure(mips.Error());
    }

    // 머티리얼에서 만든 값이 충돌에 들어가기 전에 저장했으면 해시가 다르다(4.7.4절).
    auto map = world_.With<TerrainComponent>(component, [](const TerrainComponent& value) noexcept {
        const TerrainComponentEditData* edit = value.EditData();
        return edit != nullptr ? edit->grass.CollisionHash() : ContentHash{};
    });
    if (!map) {
        return Result<bool>::Failure(map.Error());
    }

    const TerrainCollisionSizes sizes =
        TerrainCollisionBuild::Sizes(texels, mips.Value().x, mips.Value().y);
    bool stale = false;
    Array<BodyMaterial> materials(TerrainAllocator());
    Result<void> copied = Result<void>::Success();
    auto read = world_.With<TerrainCollisionComponent>(
        pair, [&](TerrainCollisionComponent& value) noexcept {
            const TerrainCollisionData* data = value.CollisionData();
            stale = data == nullptr || data->collisionSizeQuads != sizes.collisionSizeQuads ||
                    data->simpleCollisionSizeQuads != sizes.simpleCollisionSizeQuads ||
                    data->mapHash != map.Value();
            if (!stale) {
                copied = materials.TryAppend(data->materials.View());
            }
        });
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    if (!copied) {
        return Result<bool>::Failure(copied.Error());
    }

    // 재질 값은 사본이다 — 닫힌 동안 물리 재질 에셋을 고쳤으면 다시 만든다(읽기 실패도 — 다시
    // 만들기가 엔진 기본으로 대체하고 Warning을 남긴다). 충돌 소스는 짝을 빌리지 않은 채 부른다.
    for (usize index = 0; index < materials.Size() && !stale; ++index) {
        const BodyMaterial& saved = materials[index];
        if (saved.source.IsNull()) {
            continue;
        }

        BodyMaterial current;
        stale = !collision_.FindBodyMaterial(saved.source, current) || current != saved;
    }

    return Result<bool>::Success(stale);
}

Result<void> TerrainEditorMerge::OpenedCollisionComponents(const TerrainInfo& info,
                                                           Array<ObjectHandle>& out) noexcept {
    Array<ObjectHandle> children(TerrainAllocator());
    for (usize index = 0; index <= info.RegionCount(); ++index) {
        const ObjectHandle proxy = index == 0 ? info.Owner() : info.RegionAt(index - 1);
        if (proxy.IsNull()) {
            continue;
        }

        // 수를 먼저 읽고 그 크기로 다시 읽는다.
        auto counted = world_.GetComponents(proxy, Span<ObjectHandle>());
        if (!counted) {
            return Result<void>::Failure(counted.Error());
        }

        if (auto resized = children.TryResize(counted.Value()); !resized) {
            return resized;
        }

        auto read = world_.GetComponents(proxy, children.View());
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        for (usize child = 0; child < read.Value() && child < children.Size(); ++child) {
            auto state = world_.With<TerrainCollisionComponent>(
                children[child],
                [](TerrainCollisionComponent& value) noexcept { return value.GetState(); });
            if (!state) {
                // 충돌 component가 아니면 건너뛴다.
                if (state.Error() == ErrorCode::TypeMismatch) {
                    continue;
                }

                return Result<void>::Failure(state.Error());
            }

            if (state.Value() == ComponentState::PendingDestroy) {
                continue;
            }

            if (auto pushed = out.TryPushBack(children[child]); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

bool TerrainEditorMerge::OpenedCollisionDiscarded(const TerrainInfo& info, ObjectHandle pair,
                                                  ObjectHandle owner) noexcept {
    const Optional<IntVec2> key = info.CollisionComponentKey(pair);
    if (!key.HasValue() || info.FindCollisionComponent(*key) != pair) {
        return true;
    }

    return info.FindComponent(*key).IsNull() || info.ComponentProxy(*key) != owner;
}

Result<ObjectHandle> TerrainEditorMerge::AddOpenedCollisionPair(const TerrainInfo& info,
                                                                IntVec2 key, ObjectHandle proxy,
                                                                ObjectHandle component) noexcept {
    struct Placement {
        IntVec2 sectionBase{};
        Vec3d location{};
    };

    auto placement = world_.With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
        return Placement{value.sectionBase, value.RelativeLocation()};
    });
    if (!placement) {
        return Result<ObjectHandle>::Failure(placement.Error());
    }

    // 등록이 sectionBase로 색인에 들므로 값을 넣은 뒤 등록한다(EngineRuntime 17.10절).
    auto added = world_.AddComponentDeferred<TerrainCollisionComponent>(proxy);
    if (!added) {
        return Result<ObjectHandle>::Failure(added.Error());
    }

    auto placed = world_.With<TerrainCollisionComponent>(
        added.Value(), [&](TerrainCollisionComponent& value) noexcept {
            value.sectionBase = placement.Value().sectionBase;
            return value.SetRelativeLocation(placement.Value().location);
        });
    if (!placed) {
        (void)world_.DestroyComponent(added.Value());
        return Result<ObjectHandle>::Failure(placed.Error());
    }

    if (auto finished = world_.FinishAddingComponent(added.Value()); !finished) {
        return Result<ObjectHandle>::Failure(finished.Error());
    }

    // 색인이 짝을 받지 않으면(칸 겹침·할당 실패 — 지형 색인이 Error를 남긴다) 저장될 색인 밖
    // component가 되므로 없앤다.
    if (info.FindCollisionComponent(key) != added.Value()) {
        (void)world_.DestroyComponent(added.Value());
        return Result<ObjectHandle>::Failure(ErrorCode::AlreadyExists);
    }

    return Result<ObjectHandle>::Success(added.Value());
}

void TerrainEditorMerge::MarkModifiedProxies() noexcept {
    if (observers_ != nullptr) {
        MarkModifiedTerrainProxies(world_, history_);
    }
}

bool TerrainEditorMerge::ProcessAt(const char* where) noexcept {
    if (auto merged = ProcessPending(); !merged) {
        Log::Warning(LogTerrainEditor,
                     "Terrain merge processing {Where} failed; the requests stay for the next "
                     "processing point: {Error}",
                     StringView(where), ErrorCodeName(merged.Error()));
        return false;
    }

    return true;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
