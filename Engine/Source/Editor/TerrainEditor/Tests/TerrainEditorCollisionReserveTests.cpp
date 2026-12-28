// 지형 충돌 다시 만들기 예약 시험이다(Docs/Design/Terrain 4.6절 5 TN3c2 세부 — 에디터 데이터
// 빌드): proxy 충돌 mip 둘·기본 물리 재질 편집·undo·redo는 그 proxy component마다 Collision
// 예약(같은 값·진행 중 미리보기·취소는 예약 없음), region은 자기 component만(공유 속성 복사 포함),
// 처리기가 붙어 있으면 닫기·Tick이 새 값으로 다시 만든다(Transaction 밖 편집·끌기 놓기·region
// undo도), 물리 재질 에셋 변경은 그 재질을 쓰거나 요청한(proxy 기본·layer info) 지형에 Collision
// 전체 예약, layer info 변경은 weight 병합으로 충돌 소스를 다시 묻는다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Collision/BodyMaterial.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/Collision/TerrainCollisionBuild.h>
#include <TerrainTools/Collision/TerrainCollisionSource.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <TestSupport/Test.h>

#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::collision_reserve_tests_file {

using editor::TransactionScope;

namespace {

constexpr int64 ReserveChangedMip = 1;
constexpr uint64 ReserveMaterialLow = 0x7265736572766564ull;
constexpr AssetId ReserveIceMaterial = AssetId{Guid{0x1000000000000031ull, ReserveMaterialLow}};
constexpr AssetId ReserveOtherMaterial = AssetId{Guid{0x2000000000000032ull, ReserveMaterialLow}};
constexpr double ReserveIceFriction = 0.125;
// 장면 proxy의 subsection 수다(OpsSpawnTerrain).
constexpr int32 ReserveSubsections = 1;
// grass layer info를 칠 layer로 쓰는 둘째 지형의 마커다(layer info 경로 시험).
constexpr Guid ReserveGrassTerrainGuid{0x3000000000000033ull, ReserveMaterialLow};
constexpr TerrainMergeKind ReserveSettleKinds =
    TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;

// 충돌 값 소스다: 어느 layer든 물리 재질은 layerMaterial(기본 없음), 물리 재질은 ice만 값이 있다.
// FindLayer 횟수를 센다.
class ReserveCollisionTable final : public TerrainCollisionSource {
public:
    Result<void> FindLayer(const AssetId& layerInfo, TerrainCollisionLayer& out) noexcept override {
        (void)layerInfo;
        ++layerCalls;
        out = TerrainCollisionLayer{};
        out.physicalMaterial = layerMaterial;
        return Result<void>::Success();
    }

    Result<void> FindBodyMaterial(const AssetId& physicalMaterial,
                                  BodyMaterial& out) noexcept override {
        if (physicalMaterial != ReserveIceMaterial) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        out = BodyMaterial{};
        out.source = physicalMaterial;
        out.friction = ReserveIceFriction;
        return Result<void>::Success();
    }

    AssetId layerMaterial{};
    uint32 layerCalls = 0;
};

bool ReserveParsePath(World& world, const char* text, PropertyPathBuffer& path) noexcept {
    auto lease = world.Objects().Types().Acquire(ObjectTypeIdOf<TerrainProxy>());
    return lease && ParsePropertyPath(lease.Value(), StringView(text), path);
}

// object의 int32 필드(path)를 value로 쓰는 편집이다.
Result<EditOutcome> ReserveEditInt(World& world, ObjectHandle object,
                                   const PropertyPathBuffer& path, int64 value,
                                   EditOrigin origin = EditOrigin::Tool) noexcept {
    SystemAllocator allocator;
    FieldValue field(allocator);
    field.kind = ValueKind::Int32;
    field.signedInteger = value;
    const ObjectHandle objects[] = {object};
    return EditField(world.Objects(), world.Access(), objects, path.View(), field,
                     EditChangeKind::Committed, origin);
}

// object의 soft 참조 필드(path)를 material로 쓰는 편집이다(출처 Tool).
Result<EditOutcome> ReserveEditMaterial(World& world, ObjectHandle object,
                                        const PropertyPathBuffer& path,
                                        const AssetId& material) noexcept {
    SystemAllocator allocator;
    FieldValue field(allocator);
    field.kind = ValueKind::SoftObjectReference;
    field.guid = material.value;
    const ObjectHandle objects[] = {object};
    return EditField(world.Objects(), world.Access(), objects, path.View(), field,
                     EditChangeKind::Committed, EditOrigin::Tool);
}

// 끌기 쓰기: proxy collisionMipLevel을 value로 둔다.
struct ReserveMipWrite {
    World* world = nullptr;
    int32 value = 0;
};

EditWrite ReserveWriteMip(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    auto& write = *static_cast<ReserveMipWrite*>(user);
    EditWrite result;
    auto written = write.world->With<TerrainProxy>(object, [&](TerrainProxy& proxy) noexcept {
        result.changed = proxy.collisionMipLevel != write.value;
        proxy.collisionMipLevel = write.value;
        result.state = EditWriteState::Written;
    });
    if (!written) {
        result.state = EditWriteState::NotWritten;
        result.error = written.Error();
    }

    return result;
}

// 꺼낸 예약이다: 전체 종류, 주인·region component 종류, component 예약 수.
struct ReserveTaken {
    TerrainMergeKind full = TerrainMergeKind::None;
    TerrainMergeKind owner = TerrainMergeKind::None;
    TerrainMergeKind region = TerrainMergeKind::None;
    usize components = 0;
};

ReserveTaken ReserveTake(OpsScene& scene) noexcept {
    ReserveTaken taken;
    TerrainMergeBatch batch;
    if (!scene.Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch)) {
        return taken;
    }

    taken.full = batch.full;
    taken.components = batch.components.Size();
    for (const TerrainMergeRequest& request : batch.components) {
        if (request.component == scene.component) {
            taken.owner = taken.owner | request.kind;
        } else if (request.component == scene.regionComponent) {
            taken.region = taken.region | request.kind;
        }
    }

    return taken;
}

// proxy의 collisionMipLevel이다(읽지 못하면 시험 실패와 −1).
int32 ReserveMipOf(World& world, ObjectHandle proxy) noexcept {
    auto mip = world.With<TerrainProxy>(
        proxy, [](TerrainProxy& value) noexcept { return value.collisionMipLevel; });
    CHECK(mip);
    return mip ? mip.Value() : -1;
}

// 장면 지형 component(기본은 주인 component) 충돌 짝의 데이터를 read로 본다(데이터가 없으면 시험
// 실패).
template <typename Read>
void ReserveReadData(OpsScene& scene, Read&& read, ObjectHandle component = {}) noexcept {
    const TerrainInfo* info = scene.Subsystem().FindInfo(OpsTerrainGuid());
    REQUIRE(info != nullptr);
    const Optional<IntVec2> key =
        info->ComponentKey(component.IsNull() ? scene.component : component);
    REQUIRE(key.HasValue());
    const ObjectHandle pair = info->FindCollisionComponent(*key);
    REQUIRE(!pair.IsNull());
    CHECK(scene.GetWorld().With<TerrainCollisionComponent>(
        pair, [&](TerrainCollisionComponent& value) noexcept {
            REQUIRE(value.CollisionData() != nullptr);
            read(*value.CollisionData());
        }));
}

// mip(단순 형상 없음)의 복잡 형상 칸 수다.
int32 ReserveCollisionQuads(int32 mip) noexcept {
    auto texels = TerrainComponentTexels::Create(OpsQuads, ReserveSubsections);
    CHECK(texels);
    return texels ? TerrainCollisionBuild::Sizes(texels.Value(), mip, 0).collisionSizeQuads : 0;
}

// 예약을 기록 없는 구간에서 모두 처리해 장면을 맞춘다(충돌 데이터가 생긴다).
void ReserveSettle(EditorScene& editor, TerrainEditorMerge& merge) noexcept {
    REQUIRE(editor.scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), ReserveSettleKinds));
    auto scope = editor.History().BeginUnrecorded();
    REQUIRE(scope);
    REQUIRE(merge.ProcessPending());
}

} // namespace

// 주인 편집: collisionMipLevel·simpleCollisionMipLevel·defaultPhysicalMaterial을 바꾸면 주인
// component에만 Collision을 예약하고(전체 예약·병합 종류 없음 — region 값은 공유 속성 복사 전까지
// 그대로다), 같은 값은 예약하지 않으며, undo·redo도 다시 예약한다.
TEST(TerrainEditor_CollisionReserveProxyEdit) {
    EditorScene editor(OpsLayerCount, false, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    PropertyPathBuffer mip;
    REQUIRE(ReserveParsePath(world, "collisionMipLevel", mip));
    PropertyPathBuffer simpleMip;
    REQUIRE(ReserveParsePath(world, "simpleCollisionMipLevel", simpleMip));
    PropertyPathBuffer material;
    REQUIRE(ReserveParsePath(world, "defaultPhysicalMaterial", material));
    REQUIRE(!scene.HasMerge());

    {
        TransactionScope scope(editor.History(), "Collision Mip");
        auto edited = ReserveEditInt(world, scene.owner, mip, ReserveChangedMip);
        REQUIRE(edited);
        CHECK(edited.Value().written == 1);
    }

    CHECK(ReserveMipOf(world, scene.region) == 0);
    ReserveTaken taken = ReserveTake(scene);
    CHECK(taken.full == TerrainMergeKind::None);
    CHECK(taken.owner == TerrainMergeKind::Collision);
    CHECK(taken.region == TerrainMergeKind::None);
    CHECK(taken.components == 1u);

    {
        TransactionScope scope(editor.History(), "Same Mip");
        REQUIRE(ReserveEditInt(world, scene.owner, mip, ReserveChangedMip));
    }

    CHECK(!scene.HasMerge());

    REQUIRE(editor.History().Undo());
    CHECK(ReserveMipOf(world, scene.owner) == 0);
    taken = ReserveTake(scene);
    CHECK(taken.owner == TerrainMergeKind::Collision);
    CHECK(taken.region == TerrainMergeKind::None);

    REQUIRE(editor.History().Redo());
    CHECK(ReserveMipOf(world, scene.owner) == ReserveChangedMip);
    taken = ReserveTake(scene);
    CHECK(taken.owner == TerrainMergeKind::Collision);
    CHECK(taken.region == TerrainMergeKind::None);

    {
        TransactionScope scope(editor.History(), "Simple Collision Mip");
        REQUIRE(ReserveEditInt(world, scene.owner, simpleMip, ReserveChangedMip));
    }

    taken = ReserveTake(scene);
    CHECK(taken.full == TerrainMergeKind::None);
    CHECK(taken.owner == TerrainMergeKind::Collision);

    {
        TransactionScope scope(editor.History(), "Collision Material");
        REQUIRE(ReserveEditMaterial(world, scene.owner, material, ReserveIceMaterial));
    }

    taken = ReserveTake(scene);
    CHECK(taken.full == TerrainMergeKind::None);
    CHECK(taken.owner == TerrainMergeKind::Collision);

    REQUIRE(editor.History().Undo());
    taken = ReserveTake(scene);
    CHECK(taken.owner == TerrainMergeKind::Collision);
    CHECK(editor.EditorErrors() == 0);
}

// region 값만 바뀌면(공유 속성 복사 — Propagation) region component만 예약한다.
TEST(TerrainEditor_CollisionReserveRegionOnly) {
    EditorScene editor(OpsLayerCount, false, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    PropertyPathBuffer mip;
    REQUIRE(ReserveParsePath(world, "collisionMipLevel", mip));

    {
        TransactionScope scope(editor.History(), "Region Mip");
        auto edited =
            ReserveEditInt(world, scene.region, mip, ReserveChangedMip, EditOrigin::Propagation);
        REQUIRE(edited);
        CHECK(edited.Value().written == 1);
    }

    const ReserveTaken taken = ReserveTake(scene);
    CHECK(taken.full == TerrainMergeKind::None);
    CHECK(taken.owner == TerrainMergeKind::None);
    CHECK(taken.region == TerrainMergeKind::Collision);
    CHECK(taken.components == 1u);
    CHECK(editor.EditorErrors() == 0);
}

// 공유 속성 복사(주인 → region, Propagation 항목 여럿)는 값이 바뀐 region component만 예약하고,
// 그 undo도 region component를 다시 예약한다.
TEST(TerrainEditor_CollisionReserveSharedCopy) {
    EditorScene editor(OpsLayerCount, false, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    {
        auto unrecorded = editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(world.With<TerrainProxy>(scene.owner, [](TerrainProxy& proxy) noexcept {
            proxy.collisionMipLevel = static_cast<int32>(ReserveChangedMip);
        }));
    }

    const ObjectHandle regions[] = {scene.region};
    {
        TransactionScope scope(editor.History(), "Copy Shared");
        auto copied = CopyTerrainSharedProperties(world, scene.owner, regions);
        REQUIRE(copied);
        CHECK(copied.Value().written == 1);
    }

    CHECK(ReserveMipOf(world, scene.region) == ReserveChangedMip);
    ReserveTaken taken = ReserveTake(scene);
    CHECK(taken.full == TerrainMergeKind::None);
    CHECK(taken.owner == TerrainMergeKind::None);
    CHECK(taken.region == TerrainMergeKind::Collision);
    CHECK(taken.components == 1u);

    REQUIRE(editor.History().Undo());
    CHECK(ReserveMipOf(world, scene.region) == 0);
    taken = ReserveTake(scene);
    CHECK(taken.owner == TerrainMergeKind::None);
    CHECK(taken.region == TerrainMergeKind::Collision);
    CHECK(editor.EditorErrors() == 0);
}

// 진행 중 미리보기(Interactive 갱신)는 예약하지 않고, 취소는 값이 되돌아와 예약하지 않으며, 놓으면
// (Commit) 예약한다.
TEST(TerrainEditor_CollisionReserveInteractive) {
    EditorScene editor(OpsLayerCount, false, false);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    PropertyPathBuffer mip;
    REQUIRE(ReserveParsePath(world, "collisionMipLevel", mip));
    const ObjectHandle objects[] = {scene.owner};
    const EditItem items[] = {{mip.View(), EditChangeKind::Interactive}};
    ReserveMipWrite write{&world, static_cast<int32>(ReserveChangedMip)};

    {
        TransactionScope scope(editor.History(), "Drag Mip");
        auto drag = InteractiveEdit::Begin(world.Objects(), world.Access(),
                                           {objects, items, EditOrigin::Tool});
        REQUIRE(drag);
        REQUIRE(drag.Value().Update(&ReserveWriteMip, &write));
        CHECK(ReserveMipOf(world, scene.owner) == ReserveChangedMip);
        CHECK(!scene.HasMerge());
        REQUIRE(drag.Value().Cancel());
    }

    CHECK(ReserveMipOf(world, scene.owner) == 0);
    CHECK(!scene.HasMerge());

    {
        TransactionScope scope(editor.History(), "Drag Mip");
        auto drag = InteractiveEdit::Begin(world.Objects(), world.Access(),
                                           {objects, items, EditOrigin::Tool});
        REQUIRE(drag);
        REQUIRE(drag.Value().Update(&ReserveWriteMip, &write));
        CHECK(!scene.HasMerge());
        REQUIRE(drag.Value().Commit(&ReserveWriteMip, &write));
    }

    const ReserveTaken taken = ReserveTake(scene);
    CHECK(taken.owner == TerrainMergeKind::Collision);
    CHECK(editor.EditorErrors() == 0);
}

// 처리기가 붙어 있고 Transaction 밖에서 끌기를 놓으면(Commit 값이 마지막 갱신과 같아 changed가
// 아니어도) 다음 Tick이 새 mip으로 다시 만든다.
TEST(TerrainEditor_CollisionReserveDragProcessed) {
    EditorScene editor(OpsLayerCount, false, false);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    ReserveCollisionTable table;
    TerrainEditorMerge merge(world, editor.History(), paint, table, TerrainTestSplineModulation(),
                             TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());
    ReserveSettle(editor, merge);
    PropertyPathBuffer mip;
    REQUIRE(ReserveParsePath(world, "collisionMipLevel", mip));
    const ObjectHandle objects[] = {scene.owner};
    const EditItem items[] = {{mip.View(), EditChangeKind::Interactive}};
    ReserveMipWrite write{&world, static_cast<int32>(ReserveChangedMip)};
    const int32 changedQuads = ReserveCollisionQuads(static_cast<int32>(ReserveChangedMip));

    {
        auto unrecorded = editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        auto drag = InteractiveEdit::Begin(world.Objects(), world.Access(),
                                           {objects, items, EditOrigin::Tool});
        REQUIRE(drag);
        REQUIRE(drag.Value().Update(&ReserveWriteMip, &write));
        CHECK(!scene.HasMerge());
        REQUIRE(drag.Value().Commit(&ReserveWriteMip, &write));
    }

    CHECK(scene.HasMerge());
    CHECK(merge.HasNewRequests());
    merge.Tick();
    CHECK(!scene.HasMerge());
    ReserveReadData(scene, [&](const TerrainCollisionData& data) noexcept {
        CHECK(data.collisionSizeQuads == changedQuads);
    });
    CHECK(editor.EditorErrors() == 0);
}

// 처리기가 붙어 있으면: Transaction 안 편집은 닫기가 새 mip으로 다시 만들고, Transaction 밖 편집과
// undo는 다음 Tick이 다시 만든다. 기본 물리 재질은 데이터 재질 테이블에 들어간다. 물리 재질 에셋
// 변경은 그 재질을 쓰는 지형만 Collision 전체 예약하고(다른 재질은 아님, 목록이 비면 데이터가 있는
// 지형 모두) 새 예약 마커를 켠다.
TEST(TerrainEditor_CollisionReserveProcessed) {
    EditorScene editor(OpsLayerCount, false, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    ReserveCollisionTable table;
    TerrainEditorMerge merge(world, editor.History(), paint, table, TerrainTestSplineModulation(),
                             TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());
    ReserveSettle(editor, merge);
    PropertyPathBuffer mip;
    REQUIRE(ReserveParsePath(world, "collisionMipLevel", mip));
    PropertyPathBuffer material;
    REQUIRE(ReserveParsePath(world, "defaultPhysicalMaterial", material));
    const int32 fullQuads = ReserveCollisionQuads(0);
    const int32 changedQuads = ReserveCollisionQuads(static_cast<int32>(ReserveChangedMip));
    REQUIRE(fullQuads != changedQuads);
    ReserveReadData(scene, [&](const TerrainCollisionData& data) noexcept {
        CHECK(data.collisionSizeQuads == fullQuads);
        REQUIRE(data.materials.Size() == 1u);
        CHECK(data.materials[0].source.IsNull());
    });

    // 엔진 기본 재질만 쓰는 지형은 물리 재질 변경에 예약하지 않는다.
    const AssetId ice[] = {ReserveIceMaterial};
    merge.ReservePhysicalMaterialsChanged(Span<const AssetId>(ice));
    CHECK(!scene.HasMerge());
    CHECK(!merge.HasNewRequests());

    {
        TransactionScope scope(editor.History(), "Collision Mip");
        REQUIRE(ReserveEditInt(world, scene.owner, mip, ReserveChangedMip));
    }

    CHECK(!scene.HasMerge());
    ReserveReadData(scene, [&](const TerrainCollisionData& data) noexcept {
        CHECK(data.collisionSizeQuads == changedQuads);
    });

    REQUIRE(editor.History().Undo());
    merge.Tick();
    CHECK(!scene.HasMerge());
    ReserveReadData(scene, [&](const TerrainCollisionData& data) noexcept {
        CHECK(data.collisionSizeQuads == fullQuads);
    });

    // Transaction 밖 편집(기록 없음)도 처리한다(구간 끝 통지나 다음 Tick — 주인 필드 편집은
    // 병합을 예약하지 않으니 proxy의 Collision 예약을 새 예약으로 봐야 한다).
    {
        auto unrecorded = editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(ReserveEditMaterial(world, scene.owner, material, ReserveIceMaterial));
    }

    merge.Tick();
    CHECK(!scene.HasMerge());
    ReserveReadData(scene, [&](const TerrainCollisionData& data) noexcept {
        REQUIRE(data.materials.Size() == 1u);
        CHECK(data.materials[0].source == ReserveIceMaterial);
        CHECK(data.materials[0].friction == ReserveIceFriction);
    });

    const AssetId other[] = {ReserveOtherMaterial};
    merge.ReservePhysicalMaterialsChanged(Span<const AssetId>(other));
    CHECK(!scene.HasMerge());
    CHECK(!merge.HasNewRequests());
    merge.ReservePhysicalMaterialsChanged(Span<const AssetId>(ice));
    CHECK(merge.HasNewRequests());
    CHECK(scene.TakeMergeKinds() == TerrainMergeKind::Collision);
    merge.Tick();
    merge.ReservePhysicalMaterialsChanged(Span<const AssetId>());
    CHECK(scene.TakeMergeKinds() == TerrainMergeKind::Collision);
    merge.Tick();

    // 읽지 못한 기본 물리 재질(other — 소스에 없다)은 엔진 기본으로 대체돼 재질 테이블 source가
    // 비지만, proxy가 요청한 재질이라 그 에셋 변경에 예약한다(나중에 만들거나 고친 경우).
    {
        auto unrecorded = editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(ReserveEditMaterial(world, scene.owner, material, ReserveOtherMaterial));
    }

    merge.Tick();
    CHECK(!scene.HasMerge());
    ReserveReadData(scene, [&](const TerrainCollisionData& data) noexcept {
        REQUIRE(data.materials.Size() == 1u);
        CHECK(data.materials[0].source.IsNull());
    });
    CHECK(!merge.HasNewRequests());
    merge.ReservePhysicalMaterialsChanged(Span<const AssetId>(other));
    CHECK(merge.HasNewRequests());
    CHECK(scene.TakeMergeKinds() == TerrainMergeKind::Collision);
    CHECK(editor.EditorWarnings() == 0);
    CHECK(editor.EditorErrors() == 0);
}

// region 충돌 값 undo도 Tick이 처리한다(region undo는 병합하지 않지만 region hook의 Collision
// 예약을 처리기가 새 예약으로 본다).
TEST(TerrainEditor_CollisionReserveRegionUndo) {
    EditorScene editor(OpsLayerCount, false, true);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    OpsNoPaintLayers paint;
    ReserveCollisionTable table;
    TerrainEditorMerge merge(world, editor.History(), paint, table, TerrainTestSplineModulation(),
                             TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());
    ReserveSettle(editor, merge);
    PropertyPathBuffer mip;
    REQUIRE(ReserveParsePath(world, "collisionMipLevel", mip));
    const int32 fullQuads = ReserveCollisionQuads(0);
    const int32 changedQuads = ReserveCollisionQuads(static_cast<int32>(ReserveChangedMip));

    {
        TransactionScope scope(editor.History(), "Region Mip");
        REQUIRE(
            ReserveEditInt(world, scene.region, mip, ReserveChangedMip, EditOrigin::Propagation));
    }

    CHECK(!scene.HasMerge());
    ReserveReadData(
        scene,
        [&](const TerrainCollisionData& data) noexcept {
            CHECK(data.collisionSizeQuads == changedQuads);
        },
        scene.regionComponent);

    REQUIRE(editor.History().Undo());
    CHECK(ReserveMipOf(world, scene.region) == 0);
    merge.Tick();
    CHECK(!scene.HasMerge());
    ReserveReadData(
        scene,
        [&](const TerrainCollisionData& data) noexcept {
            CHECK(data.collisionSizeQuads == fullQuads);
        },
        scene.regionComponent);
    CHECK(editor.EditorErrors() == 0);
}

// layer info 변경(물리 재질·최소 weight)은 weight 전체 병합이 충돌 단계로 이어져 충돌 소스를 다시
// 묻는다(새 코드 없이 — 4.6절 5). grass layer info를 칠 layer로 쓰는 지형(둘째)만 예약된다.
TEST(TerrainEditor_CollisionReserveLayerInfo) {
    EditorScene editor(OpsLayerCount, false, false);
    REQUIRE(editor.ready);
    OpsScene& scene = editor.scene;
    World& world = editor.GetWorld();
    const OpsTargetLayer grassOnly[] = {{.name = "Grass", .layerInfo = OpsGrass}};
    OpsSpawned grassTerrain;
    REQUIRE(OpsSpawnTerrain(world, scene.fixture.names, OpsLayerCount, true,
                            Span<const OpsTargetLayer>(grassOnly), grassTerrain,
                            ReserveGrassTerrainGuid));
    OpsPaintTable paint;
    ReserveCollisionTable table;
    TerrainEditorMerge merge(world, editor.History(), paint, table, TerrainTestSplineModulation(),
                             TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());
    REQUIRE(scene.Subsystem().RequestFullMerge(ReserveGrassTerrainGuid, ReserveSettleKinds));
    ReserveSettle(editor, merge);
    const uint32 calls = table.layerCalls;
    REQUIRE(calls > 0u);

    const AssetId grass[] = {OpsGrass};
    merge.ReservePaintLayersChanged(grass);
    TerrainWorldSubsystem& subsystem = scene.Subsystem();
    CHECK(!scene.HasMerge());
    CHECK(subsystem.HasMergeRequests(ReserveGrassTerrainGuid));
    CHECK(merge.HasNewRequests());
    merge.Tick();
    CHECK(!subsystem.HasMergeRequests(ReserveGrassTerrainGuid));
    CHECK(table.layerCalls > calls);

    // layer info가 가리키는 물리 재질(other — 소스에 없어 엔진 기본으로 대체)도 요청한 재질이라 그
    // 에셋 변경에 칠 layer가 있는 지형을 예약한다.
    const AssetId other[] = {ReserveOtherMaterial};
    merge.ReservePhysicalMaterialsChanged(Span<const AssetId>(other));
    CHECK(!subsystem.HasMergeRequests(ReserveGrassTerrainGuid));
    CHECK(!merge.HasNewRequests());
    table.layerMaterial = ReserveOtherMaterial;
    merge.ReservePhysicalMaterialsChanged(Span<const AssetId>(other));
    CHECK(subsystem.HasMergeRequests(ReserveGrassTerrainGuid));
    CHECK(merge.HasNewRequests());
    CHECK(editor.EditorErrors() == 0);
}

} // namespace rocks::test::terrain_editor::collision_reserve_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
