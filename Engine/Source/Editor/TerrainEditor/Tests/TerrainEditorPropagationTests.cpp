// 주인 지형 편집의 region 전파 시험이다(Docs/Design/Terrain 2.7절 TN2d6 — 에디터 데이터 빌드):
// 상속·덮어쓰기 가능 값이 region 모두에 가고 덮어쓰기 마커가 있는 필드와 다른 지형의 region은
// 그대로, 주인을 옮기면 region이 따라 놓임, undo·redo 한 번에 함께, 끄는 동안은 그대로이고 값이
// 같은 채 놓을 때 전파, 취소·공유 속성이 아닌 필드·region root 편집은 전파 없음, 한 Transaction의
// 여러 편집은 region마다 한 번, Transaction 밖 편집은 다음 Tick(그 사이 다른 Transaction의 닫기·
// 취소에 섞이지 않음), 파괴 대기 region은 빼고 나머지에 전파, 전파한 충돌 값은 같은 닫기에서
// region 충돌을 다시 만듦.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::propagation_tests_file {

using editor::TransactionScope;

namespace {

constexpr int64 PropagateMaxLod = 2;
constexpr int64 PropagateMip = 1;
constexpr double PropagateMoveX = 500.0;
constexpr double PropagateScale = 2.0;
// z축 90도 회전의 quaternion 두 성분이다(정규화된 값 — 멤버마다 편집한다).
constexpr double PropagateQuarterTurn = 0.70710678118654757;
constexpr Guid PropagateOtherGuid{0x5150, 0x0201};
constexpr IntVec2 PropagateRegionBase{OpsQuads, 0};
constexpr IntVec2 PropagateSecondBase{0, OpsQuads};

// 편집 묶음마다 region proxy·region root 쓰기를 센다.
class PropagateCounter final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch&) noexcept override {
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        for (const EditObjectResult& result : batch.results) {
            regionWrites += result.object == region && result.changed ? 1u : 0u;
            rootWrites += result.object == root && result.changed ? 1u : 0u;
        }
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    void OnUndoApplied(const EditBatch&) noexcept override {
    }

    ObjectHandle region{};
    ObjectHandle root{};
    uint32 regionWrites = 0;
    uint32 rootWrites = 0;
};

// 끌기의 쓰기 상태다.
struct PropagateDragWrite {
    World* world = nullptr;
    const PropertyPathBuffer* path = nullptr;
    const FieldValue* value = nullptr;
};

EditWrite PropagateWriteDrag(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& write = *static_cast<const PropagateDragWrite*>(user);
    if (auto written = PathWrite(write.world->Objects(), write.world->Access(), object,
                                 write.path->View(), *write.value);
        !written) {
        return EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
}

ObjectHandle PropagateRootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

// 주인과 region 둘((1, 0)은 component 하나, (0, 1)은 빈 region)에 처리기를 단 장면이다.
struct PropagateRig {
    PropagateRig() noexcept
        : editor(OpsLayerCount, false, true),
          merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(),
                TerrainTestSplineModulation(), TerrainTestSplineMeshes()) {
        World& world = editor.GetWorld();
        if (!editor.ready || !merge.Attach()) {
            return;
        }

        auto spawned = world.SpawnActorDeferred<TerrainRegion>();
        if (!spawned) {
            return;
        }

        second = spawned.Value();
        const bool filled = world
                                .With<TerrainProxy>(second,
                                                    [](TerrainProxy& proxy) noexcept {
                                                        proxy.terrainGuid = OpsTerrainGuid();
                                                        proxy.sectionBase = PropagateSecondBase;
                                                        proxy.componentSizeQuads = OpsQuads;
                                                        proxy.subsectionSizeQuads = OpsQuads;
                                                        proxy.numSubsections = 1;
                                                    })
                                .IsOk();
        ready = filled && world.FinishSpawning(second).IsOk() && Settle();
    }

    ~PropagateRig() {
        merge.Detach();
    }

    // 지형 전체를 병합해 장면을 맞춘다(충돌 데이터가 생긴다).
    bool Settle() noexcept {
        auto unrecorded = editor.History().BeginUnrecorded();
        return unrecorded &&
               editor.scene.Subsystem()
                   .RequestFullMerge(OpsTerrainGuid(),
                                     TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap)
                   .IsOk() &&
               merge.ProcessPending().IsOk();
    }

    World& GetWorld() noexcept {
        return editor.GetWorld();
    }

    ObjectHandle Owner() const noexcept {
        return editor.scene.owner;
    }

    ObjectHandle Region() const noexcept {
        return editor.scene.region;
    }

    FieldValue Int(int64 number) noexcept {
        FieldValue value(editor.allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        return value;
    }

    FieldValue Double(double number) noexcept {
        FieldValue value(editor.allocator);
        value.kind = ValueKind::Float64;
        value.float64 = number;
        return value;
    }

    // proxy의 필드 name을 number(int32)로 편집한다(Transaction은 부르는 쪽).
    bool EditInt(ObjectHandle target, const char* name, int64 number) noexcept {
        return Edit(ObjectTypeIdOf<TerrainProxy>(), target, name, Int(number));
    }

    bool EditBool(ObjectHandle target, const char* name, bool set) noexcept {
        FieldValue value(editor.allocator);
        value.kind = ValueKind::Bool;
        value.boolean = set;
        return Edit(ObjectTypeIdOf<TerrainProxy>(), target, name, value);
    }

    // actor root의 relativeTransform 멤버를 number로 편집한다.
    bool EditRoot(ObjectHandle actor, const char* name, double number) noexcept {
        return Edit(ObjectTypeIdOf<SceneComponent>(), PropagateRootOf(GetWorld(), actor), name,
                    Double(number));
    }

    // 끌기 하나다: 시작 → value로 갱신 → Tick → dragging() → 같은 값으로 놓기.
    template <typename Dragging>
    bool Drag(TypeId type, ObjectHandle target, const char* name, const FieldValue& value,
              Dragging&& dragging) noexcept {
        World& world = GetWorld();
        auto lease = world.Objects().Types().Acquire(type);
        PropertyPathBuffer path;
        if (!lease || !ParsePropertyPath(lease.Value(), StringView(name), path)) {
            return false;
        }

        const ObjectHandle targets[] = {target};
        const EditItem items[] = {{path.View(), EditChangeKind::Interactive}};
        auto drag = InteractiveEdit::Begin(world.Objects(), world.Access(),
                                           {targets, items, EditOrigin::User});
        PropagateDragWrite write{&world, &path, &value};
        if (!drag || !drag.Value().Update(&PropagateWriteDrag, &write)) {
            return false;
        }

        merge.Tick();
        dragging();
        return drag.Value().Commit(&PropagateWriteDrag, &write).IsOk();
    }

    bool Edit(TypeId type, ObjectHandle target, const char* name,
              const FieldValue& value) noexcept {
        World& world = GetWorld();
        auto lease = world.Objects().Types().Acquire(type);
        PropertyPathBuffer path;
        if (!lease || !ParsePropertyPath(lease.Value(), StringView(name), path)) {
            return false;
        }

        const ObjectHandle targets[] = {target};
        return EditField(world.Objects(), world.Access(), targets, path.View(), value,
                         EditChangeKind::Committed, EditOrigin::User)
            .IsOk();
    }

    int32 MaxLod(ObjectHandle actor) noexcept {
        auto read = GetWorld().With<TerrainProxy>(
            actor, [](TerrainProxy& proxy) noexcept { return proxy.maxLodLevel; });
        return read ? read.Value() : -100;
    }

    bool CastShadow(ObjectHandle actor) noexcept {
        auto read = GetWorld().With<TerrainProxy>(
            actor, [](TerrainProxy& proxy) noexcept { return proxy.castShadow; });
        CHECK(read);
        return read && read.Value();
    }

    Transform Root(ObjectHandle actor) noexcept {
        World& world = GetWorld();
        auto read = world.With<SceneComponent>(
            PropagateRootOf(world, actor),
            [](SceneComponent& scene) noexcept { return scene.RelativeTransform(); });
        CHECK(read);
        return read ? read.Value() : Transform::Identity();
    }

    // region이 주인 로컬 base 자리에 주인과 같은 회전·scale로 놓였는지다.
    bool Follows(ObjectHandle region, IntVec2 base) noexcept {
        const Transform owner = Root(Owner());
        const Transform placed = Root(region);
        const Vec3d local(static_cast<double>(base.x), static_cast<double>(base.y), 0.0);
        return placed.translation == owner.TransformPoint(local) &&
               placed.rotation == owner.rotation && placed.scale == owner.scale;
    }

    EditorScene editor;
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge;
    ObjectHandle second{};
    bool ready = false;
};

} // namespace

// 상속 값은 region 둘 모두에, 덮어쓰기 가능 값은 마커 없는 region에만 간다. undo·redo 한 번이
// 주인과 region을 함께 되돌린다. 다른 지형의 region은 그대로다.
TEST(TerrainEditor_PropagateSharedProperties) {
    PropagateRig rig;
    REQUIRE(rig.ready);
    World& world = rig.GetWorld();
    auto other = world.SpawnActorDeferred<TerrainRegion>();
    REQUIRE(other);
    REQUIRE(world.With<TerrainProxy>(other.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = PropagateOtherGuid;
        proxy.componentSizeQuads = OpsQuads;
        proxy.subsectionSizeQuads = OpsQuads;
        proxy.numSubsections = 1;
    }));
    REQUIRE(world.FinishSpawning(other.Value()));
    const int32 otherBefore = rig.MaxLod(other.Value());
    const int32 before = rig.MaxLod(rig.Owner());
    const bool shadow = rig.CastShadow(rig.Owner());
    {
        TransactionScope scope(rig.editor.History(), "Mark Shadow");
        const ObjectHandle marked[] = {rig.second};
        REQUIRE(SetTerrainSharedPropertyOverride(world, rig.Owner(), marked, "castShadow", true,
                                                 EditOrigin::User));
    }

    {
        TransactionScope scope(rig.editor.History(), "Edit Terrain");
        REQUIRE(rig.EditInt(rig.Owner(), "maxLodLevel", PropagateMaxLod));
        REQUIRE(rig.EditBool(rig.Owner(), "castShadow", !shadow));
        // 전파는 닫을 때다.
        CHECK(rig.MaxLod(rig.Region()) == before);
    }

    CHECK(rig.MaxLod(rig.Region()) == PropagateMaxLod);
    CHECK(rig.MaxLod(rig.second) == PropagateMaxLod);
    CHECK(otherBefore != PropagateMaxLod && rig.MaxLod(other.Value()) == otherBefore);
    CHECK(rig.CastShadow(rig.Region()) == !shadow);
    CHECK(rig.CastShadow(rig.second) == shadow);

    REQUIRE(rig.editor.History().Undo());
    CHECK(rig.MaxLod(rig.Owner()) == before);
    CHECK(rig.MaxLod(rig.Region()) == before && rig.MaxLod(rig.second) == before);
    CHECK(rig.CastShadow(rig.Region()) == shadow);

    REQUIRE(rig.editor.History().Redo());
    CHECK(rig.MaxLod(rig.Region()) == PropagateMaxLod);
    CHECK(rig.MaxLod(rig.second) == PropagateMaxLod);
    CHECK(rig.CastShadow(rig.Region()) == !shadow);
    CHECK(rig.editor.EditorErrors() == 0 && rig.editor.BackendWarnings() == 0);
}

// 주인을 옮기고 돌리고 키우면 region 둘이 따라 놓이고, undo 한 번에 함께 돌아온다.
TEST(TerrainEditor_PropagateTransform) {
    PropagateRig rig;
    REQUIRE(rig.ready);
    const Transform region = rig.Root(rig.Region());
    REQUIRE(rig.Follows(rig.Region(), PropagateRegionBase));
    REQUIRE(rig.Follows(rig.second, PropagateSecondBase));

    {
        TransactionScope scope(rig.editor.History(), "Move Terrain");
        REQUIRE(rig.EditRoot(rig.Owner(), "relativeTransform.translation.x", PropagateMoveX));
        REQUIRE(rig.EditRoot(rig.Owner(), "relativeTransform.rotation.z", PropagateQuarterTurn));
        REQUIRE(rig.EditRoot(rig.Owner(), "relativeTransform.rotation.w", PropagateQuarterTurn));
        REQUIRE(rig.EditRoot(rig.Owner(), "relativeTransform.scale.x", PropagateScale));
    }

    CHECK(rig.Root(rig.Owner()).translation.x == PropagateMoveX);
    CHECK(rig.Follows(rig.Region(), PropagateRegionBase));
    CHECK(rig.Follows(rig.second, PropagateSecondBase));

    REQUIRE(rig.editor.History().Undo());
    const Transform undone = rig.Root(rig.Region());
    CHECK(undone.translation == region.translation && undone.rotation == region.rotation &&
          undone.scale == region.scale);
    CHECK(rig.Follows(rig.second, PropagateSecondBase));

    REQUIRE(rig.editor.History().Redo());
    CHECK(rig.Follows(rig.Region(), PropagateRegionBase));
    CHECK(rig.editor.EditorErrors() == 0 && rig.editor.BackendWarnings() == 0);
}

// 끄는 동안(Interactive)은 region이 그대로고, 마지막 갱신과 같은 값으로 놓아도 전파한다.
TEST(TerrainEditor_PropagateAfterDrag) {
    PropagateRig rig;
    REQUIRE(rig.ready);
    const int32 before = rig.MaxLod(rig.Region());
    {
        TransactionScope scope(rig.editor.History(), "Drag Max LOD");
        REQUIRE(rig.Drag(ObjectTypeIdOf<TerrainProxy>(), rig.Owner(), "maxLodLevel",
                         rig.Int(PropagateMaxLod), [&]() noexcept {
                             CHECK(rig.MaxLod(rig.Owner()) == PropagateMaxLod);
                             CHECK(rig.MaxLod(rig.Region()) == before);
                         }));
    }

    CHECK(rig.MaxLod(rig.Region()) == PropagateMaxLod);
    {
        TransactionScope scope(rig.editor.History(), "Drag Terrain");
        REQUIRE(
            rig.Drag(ObjectTypeIdOf<SceneComponent>(), PropagateRootOf(rig.GetWorld(), rig.Owner()),
                     "relativeTransform.translation.x", rig.Double(PropagateMoveX),
                     [&]() noexcept { CHECK(!rig.Follows(rig.Region(), PropagateRegionBase)); }));
    }

    CHECK(rig.Root(rig.Owner()).translation.x == PropagateMoveX);
    CHECK(rig.Follows(rig.Region(), PropagateRegionBase));
    CHECK(rig.editor.EditorErrors() == 0);
}

// 취소한 Transaction은 region에 쓰지 않고, 다음 Transaction에도 남지 않는다.
TEST(TerrainEditor_PropagateCancelled) {
    PropagateRig rig;
    REQUIRE(rig.ready);
    const int32 before = rig.MaxLod(rig.Region());
    PropagateCounter counter;
    counter.region = rig.Region();
    REQUIRE(rig.GetWorld().Objects().GetEditObservers()->Add(counter));
    editor::TransactionHistory& history = rig.editor.History();
    auto opened = history.Begin("Edit Terrain");
    REQUIRE(opened);
    REQUIRE(rig.EditInt(rig.Owner(), "maxLodLevel", PropagateMaxLod));
    REQUIRE(history.Cancel(opened.Value()));
    CHECK(rig.MaxLod(rig.Owner()) == before && rig.MaxLod(rig.Region()) == before);

    {
        TransactionScope scope(history, "Edit Region Actor");
        REQUIRE(rig.EditRoot(rig.Region(), "relativeTransform.translation.z", PropagateMoveX));
    }

    rig.merge.Tick();
    CHECK(counter.regionWrites == 0);
    CHECK(rig.Root(rig.Region()).translation.z == PropagateMoveX);
    rig.GetWorld().Objects().GetEditObservers()->Remove(counter);
    CHECK(rig.editor.EditorErrors() == 0);
}

// 한 Transaction의 여러 편집은 region을 한 번만 쓴다. 공유 속성이 아닌 필드는 전파하지 않는다.
TEST(TerrainEditor_PropagateOncePerTransaction) {
    PropagateRig rig;
    REQUIRE(rig.ready);
    PropagateCounter counter;
    counter.region = rig.Region();
    counter.root = PropagateRootOf(rig.GetWorld(), rig.Region());
    REQUIRE(rig.GetWorld().Objects().GetEditObservers()->Add(counter));
    {
        TransactionScope scope(rig.editor.History(), "Edit Terrain");
        REQUIRE(rig.EditInt(rig.Owner(), "maxLodLevel", PropagateMaxLod));
        REQUIRE(rig.EditInt(rig.Owner(), "collisionMipLevel", PropagateMip));
        REQUIRE(rig.EditRoot(rig.Owner(), "relativeTransform.translation.x", PropagateMoveX));
        REQUIRE(rig.EditRoot(rig.Owner(), "relativeTransform.scale.x", PropagateScale));
        CHECK(counter.regionWrites == 0 && counter.rootWrites == 0);
    }

    CHECK(counter.regionWrites == 1 && counter.rootWrites == 1);

    {
        TransactionScope scope(rig.editor.History(), "Edit Section Base");
        REQUIRE(FindTerrainSharedProperty("sectionBase") == nullptr);
        REQUIRE(rig.EditInt(rig.Owner(), "sectionBase.x", OpsQuads));
        REQUIRE(rig.EditInt(rig.Owner(), "sectionBase.x", 0));
    }

    CHECK(counter.regionWrites == 1 && counter.rootWrites == 1);
    rig.GetWorld().Objects().GetEditObservers()->Remove(counter);
    CHECK(rig.editor.EditorErrors() == 0);
}

// Transaction 밖(기록 없는 구간) 편집은 닫기 지점이 없어 다음 Tick이 전파한다.
TEST(TerrainEditor_PropagateUnrecordedAtTick) {
    PropagateRig rig;
    REQUIRE(rig.ready);
    const int32 before = rig.MaxLod(rig.Region());
    {
        auto unrecorded = rig.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(rig.EditInt(rig.Owner(), "maxLodLevel", PropagateMaxLod));
    }

    CHECK(rig.MaxLod(rig.Region()) == before);
    rig.merge.Tick();
    CHECK(rig.MaxLod(rig.Region()) == PropagateMaxLod);
    CHECK(rig.MaxLod(rig.second) == PropagateMaxLod);
    CHECK(rig.editor.EditorErrors() == 0 && rig.editor.BackendWarnings() == 0);
}

// 기록 없는 주인 편집의 전파는 그 사이 닫거나 취소한 다른 Transaction에 섞이지 않는다: 닫기가 쓰지
// 않아 그 undo가 region만 되돌리지 않고, 취소가 표시를 지우지 않는다.
TEST(TerrainEditor_PropagateKeepsTransactionsApart) {
    PropagateRig rig;
    REQUIRE(rig.ready);
    editor::TransactionHistory& history = rig.editor.History();
    const int32 before = rig.MaxLod(rig.Region());
    {
        auto unrecorded = history.BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(rig.EditInt(rig.Owner(), "maxLodLevel", PropagateMaxLod));
    }

    {
        TransactionScope scope(history, "Edit Region Actor");
        REQUIRE(rig.EditRoot(rig.Region(), "relativeTransform.translation.z", PropagateMoveX));
    }

    CHECK(rig.MaxLod(rig.Region()) == before);
    auto opened = history.Begin("Cancelled Edit");
    REQUIRE(opened);
    REQUIRE(rig.EditRoot(rig.second, "relativeTransform.translation.z", PropagateMoveX));
    REQUIRE(history.Cancel(opened.Value()));
    CHECK(rig.MaxLod(rig.Region()) == before);

    rig.merge.Tick();
    CHECK(rig.MaxLod(rig.Region()) == PropagateMaxLod);
    CHECK(rig.MaxLod(rig.second) == PropagateMaxLod);
    CHECK(rig.editor.EditorErrors() == 0);
}

// 파괴 대기 region(정리 전)은 빼고 나머지 region에 전파한다.
TEST(TerrainEditor_PropagateSkipsPendingDestroy) {
    PropagateRig rig;
    REQUIRE(rig.ready);
    World& world = rig.GetWorld();
    {
        auto unrecorded = rig.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(world.DestroyActor(rig.second));
    }

    REQUIRE(world.IsPendingDestroy(rig.second));
    {
        TransactionScope scope(rig.editor.History(), "Edit Terrain");
        REQUIRE(rig.EditInt(rig.Owner(), "maxLodLevel", PropagateMaxLod));
        REQUIRE(rig.EditRoot(rig.Owner(), "relativeTransform.translation.x", PropagateMoveX));
    }

    CHECK(rig.MaxLod(rig.Region()) == PropagateMaxLod);
    CHECK(rig.Follows(rig.Region(), PropagateRegionBase));
    CHECK(rig.editor.EditorErrors() == 0);
}

// 전파한 충돌 값은 같은 닫기에서 region 충돌을 다시 만들고, undo가 되돌린다.
TEST(TerrainEditor_PropagateRebuildsRegionCollision) {
    PropagateRig rig;
    REQUIRE(rig.ready);
    World& world = rig.GetWorld();
    const auto quads = [&]() noexcept {
        const TerrainInfo* info = rig.editor.scene.Subsystem().FindInfo(OpsTerrainGuid());
        const ObjectHandle pair =
            info != nullptr ? info->FindCollisionComponent(IntVec2{1, 0}) : ObjectHandle{};
        int32 found = 0;
        (void)world.With<TerrainCollisionComponent>(
            pair, [&](TerrainCollisionComponent& value) noexcept {
                found = value.CollisionData() != nullptr ? value.CollisionData()->collisionSizeQuads
                                                         : 0;
            });
        return found;
    };
    const int32 before = quads();
    REQUIRE(before > 0);
    {
        TransactionScope scope(rig.editor.History(), "Collision Mip");
        REQUIRE(rig.EditInt(rig.Owner(), "collisionMipLevel", PropagateMip));
    }

    const int32 after = quads();
    CHECK(after > 0 && after < before);
    CHECK(!rig.editor.scene.HasMerge());
    REQUIRE(rig.editor.History().Undo());
    CHECK(quads() == before);
    CHECK(rig.editor.EditorErrors() == 0);
}

} // namespace rocks::test::terrain_editor::propagation_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
