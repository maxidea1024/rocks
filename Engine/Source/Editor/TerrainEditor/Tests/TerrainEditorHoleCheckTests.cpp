// 뚫리지 않는 구멍 찾기의 시험이다(Docs/Design/Terrain 14.7.4절 TN5f2 — 에디터 데이터 빌드): 비어
// 있는 머티리얼과 엔진 기본, 구멍 머티리얼, 다시 생긴 구멍, 끄는 중과 열린 Transaction, 읽지 못하는
// 머티리얼, 셸 알림의 내용.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainEditor/TerrainEditorHoleCheck.h>
#include <TerrainEditor/TerrainHoleMaterialSource.h>
#include <TestSupport/Test.h>

#include "../Private/TerrainEditorHoleNotice.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::hole_check_tests_file {

using editor::TransactionScope;

namespace {

constexpr uint64 HoleGuidHigh = 0x7465727261686f6cull;
constexpr AssetId HoleGround{Guid{HoleGuidHigh, 1}};
constexpr AssetId HoleEngineChild{Guid{HoleGuidHigh, 2}};
constexpr AssetId HoleBroken{Guid{HoleGuidHigh, 3}};

// 머티리얼 답을 정해 둔 소스다. HoleGround는 뚫리고 HoleEngineChild는 뚫리지 않는다.
class HoleTable final : public TerrainHoleMaterialSource {
public:
    Result<TerrainHoleMasking> Find(const AssetId& material) noexcept override {
        ++calls;
        CHECK(!material.IsNull());
        if (material == HoleBroken && brokenError != ErrorCode::None) {
            return Result<TerrainHoleMasking>::Failure(brokenError);
        }

        return Result<TerrainHoleMasking>::Success(material == HoleGround
                                                       ? TerrainHoleMasking::OverrideToMasked
                                                       : TerrainHoleMasking::Impossible);
    }

    ErrorCode brokenError = ErrorCode::NotFound;
    uint32 calls = 0;
};

// 주인과 region에 component가 하나씩 있는 지형과 검사다.
struct HoleScene {
    HoleScene() noexcept {
        ready = editor.ready && holes.Attach().IsOk();
    }

    // component의 배치에 구멍 layer를 넣거나 뺀다.
    void SetHole(ObjectHandle component, bool painted) noexcept {
        CHECK(editor.GetWorld().With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept {
                value.weightmapLayerAllocations.Clear();
                if (painted) {
                    TerrainWeightmapAllocation hole(TerrainAllocator());
                    hole.layerInfo.asset = EngineTerrainHoleLayerId;
                    CHECK(value.weightmapLayerAllocations.TryPushBack(Move(hole)));
                }
            }));
    }

    // 주인과 region의 지형 머티리얼을 바꾼다.
    void SetMaterial(const AssetId& material) noexcept {
        for (const ObjectHandle proxy : {editor.scene.owner, editor.scene.region}) {
            CHECK(editor.GetWorld().With<TerrainProxy>(proxy, [&](TerrainProxy& value) noexcept {
                value.terrainMaterial.asset = material;
            }));
        }
    }

    // 주인 component의 forcedLod를 편집한다(관찰자가 보는 편집).
    bool Edit(int64 number) noexcept {
        FieldValue value(editor.allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        return EditOne(editor.scene.component, ObjectTypeIdOf<TerrainComponent>(), "forcedLod",
                       value);
    }

    // 주인 proxy의 negativeZBoundsExtension을 편집한다.
    bool EditProxy(float number) noexcept {
        FieldValue value(editor.allocator);
        value.kind = ValueKind::Float32;
        value.float32 = number;
        return EditOne(editor.scene.owner, ObjectTypeIdOf<TerrainProxy>(),
                       "negativeZBoundsExtension", value);
    }

    bool EditOne(ObjectHandle object, const TypeId& type, StringView field,
                 const FieldValue& value) noexcept {
        World& world = editor.GetWorld();
        auto lease = world.Objects().Types().Acquire(type);
        PropertyPathBuffer path;
        if (!lease || !ParsePropertyPath(lease.Value(), field, path)) {
            return false;
        }

        const ObjectHandle targets[] = {object};
        return EditField(world.Objects(), world.Access(), targets, path.View(), value,
                         EditChangeKind::Committed, EditOrigin::User)
            .IsOk();
    }

    EditorScene editor{OpsLayerCount, false, true};
    HoleTable table;
    TerrainEditorHoleCheck holes{editor.GetWorld(), editor.History(), table};
    bool ready = false;
};

} // namespace

// 새로 생겼을 때만 참이다. 머티리얼이 뚫리면 잊고, 다시 막히면 다시 알린다.
TEST(TerrainEditor_HoleCheckFindsInvisibleHoles) {
    HoleScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle owner = scene.editor.scene.component;
    const ObjectHandle region = scene.editor.scene.regionComponent;
    CHECK(!scene.holes.Tick(0) && scene.holes.InvisibleCount() == 0);

    // 렌더 자료를 처리하지 않았으면 보지 않는다. 비어 있는 머티리얼은 묻지 않고 막힌 것이다.
    scene.SetHole(owner, true);
    CHECK(!scene.holes.Tick(0));
    CHECK(scene.holes.Tick(1) && scene.holes.InvisibleCount() == 1);
    CHECK(!scene.holes.Tick(1) && !scene.holes.Tick(2));
    CHECK(scene.table.calls == 0);
    scene.SetHole(region, true);
    CHECK(scene.holes.Tick(3) && scene.holes.InvisibleCount() == 2);

    // 머티리얼 하나는 한 번만 묻는다.
    scene.SetMaterial(HoleGround);
    CHECK(!scene.holes.Tick(4) && scene.holes.InvisibleCount() == 0);
    CHECK(scene.table.calls == 1);
    scene.SetMaterial(HoleEngineChild);
    scene.holes.ReserveCheck();
    CHECK(scene.holes.Tick(4) && scene.holes.InvisibleCount() == 2);

    // 구멍 머티리얼을 주면 원본을 보지 않는다. 다시 비우면 새로 생긴 것이다.
    const auto setHoleMaterial = [&](const AssetId& material) noexcept {
        CHECK(scene.editor.GetWorld().With<TerrainComponent>(
            owner, [&](TerrainComponent& value) noexcept {
                value.overrideHoleMaterial.asset = material;
            }));
    };
    setHoleMaterial(HoleGround);
    CHECK(!scene.holes.Tick(5) && scene.holes.InvisibleCount() == 1);
    setHoleMaterial(AssetId{});
    CHECK(scene.holes.Tick(6) && scene.holes.InvisibleCount() == 2);
    scene.SetHole(owner, false);
    scene.SetHole(region, false);
    CHECK(!scene.holes.Tick(7) && scene.holes.InvisibleCount() == 0);

    // 떼면 잊고, 떼어 있는 동안에는 보지 않는다.
    scene.SetHole(owner, true);
    CHECK(scene.holes.Tick(8));
    scene.holes.Detach();
    CHECK(scene.holes.InvisibleCount() == 0 && !scene.holes.Tick(9));
    REQUIRE(scene.holes.Attach());
    CHECK(scene.holes.Tick(9));
    CHECK(scene.editor.EditorErrors() == 0 && scene.editor.EditorWarnings() == 0);
    scene.holes.Detach();
    REQUIRE(scene.editor.GetWorld().Shutdown());
}

// 지형 편집과 undo 뒤에도 본다. 끄는 중이거나 Transaction이 열려 있으면 닫힌 뒤로 미룬다.
TEST(TerrainEditor_HoleCheckWaitsForEdits) {
    HoleScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle component = scene.editor.scene.component;
    CHECK(!scene.holes.Tick(0));
    scene.SetHole(component, true);
    {
        TransactionScope scope(scene.editor.History(), "Edit Terrain");
        REQUIRE(scene.Edit(1));
        CHECK(!scene.holes.Tick(0));
    }

    CHECK(scene.holes.Tick(0));
    scene.SetHole(component, false);
    CHECK(!scene.holes.Tick(0) && scene.holes.InvisibleCount() == 1);
    REQUIRE(scene.editor.History().Undo());
    CHECK(!scene.holes.Tick(0) && scene.holes.InvisibleCount() == 0);

    scene.SetHole(component, true);
    World& world = scene.editor.GetWorld();
    auto lease = world.Objects().Types().Acquire(ObjectTypeIdOf<TerrainComponent>());
    PropertyPathBuffer path;
    REQUIRE(lease && ParsePropertyPath(lease.Value(), StringView("forcedLod"), path));
    const ObjectHandle objects[] = {component};
    const EditItem items[] = {{path.View(), EditChangeKind::Interactive}};
    auto drag =
        InteractiveEdit::Begin(world.Objects(), world.Access(), {objects, items, EditOrigin::Tool});
    REQUIRE(drag);
    CHECK(!scene.holes.Tick(1));
    REQUIRE(drag.Value().Cancel());
    CHECK(scene.holes.Tick(1));

    // 렌더 자료 처리가 없어도 취소만으로 다시 본다.
    scene.SetHole(component, false);
    auto cancelled =
        InteractiveEdit::Begin(world.Objects(), world.Access(), {objects, items, EditOrigin::Tool});
    REQUIRE(cancelled);
    REQUIRE(cancelled.Value().Cancel());
    CHECK(!scene.holes.Tick(1) && scene.holes.InvisibleCount() == 0);

    // 지형 proxy의 편집도 본다.
    scene.SetHole(component, true);
    CHECK(!scene.holes.Tick(1));
    REQUIRE(scene.EditProxy(1.0f));
    CHECK(scene.holes.Tick(1));
    CHECK(scene.editor.EditorErrors() == 0 && scene.editor.EditorWarnings() == 0);
    scene.holes.Detach();
    REQUIRE(world.Shutdown());
}

// 읽지 못하는 머티리얼은 막힌 것으로 보지 않고, 읽지 못하게 된 때 한 번만 Warning을 남긴다.
TEST(TerrainEditor_HoleCheckWarnsOncePerUnreadableMaterial) {
    HoleScene scene;
    REQUIRE(scene.ready);
    scene.SetHole(scene.editor.scene.component, true);
    scene.SetHole(scene.editor.scene.regionComponent, true);
    scene.SetMaterial(HoleBroken);
    CHECK(!scene.holes.Tick(1) && scene.holes.InvisibleCount() == 0);
    CHECK(scene.editor.EditorWarnings() == 1 && scene.table.calls == 1);
    CHECK(!scene.holes.Tick(2));
    CHECK(scene.editor.EditorWarnings() == 1 && scene.table.calls == 2);

    scene.table.brokenError = ErrorCode::None;
    CHECK(scene.holes.Tick(3) && scene.holes.InvisibleCount() == 2);
    scene.table.brokenError = ErrorCode::NotFound;
    CHECK(!scene.holes.Tick(4));
    CHECK(scene.editor.EditorWarnings() == 2 && scene.editor.EditorErrors() == 0);
    scene.holes.Detach();
    REQUIRE(scene.editor.GetWorld().Shutdown());
}

// 볼 수 없는 component 하나가 다른 component의 알림을 막지 않는다. Warning은 새로 생겼을 때
// 한 번이다.
TEST(TerrainEditor_HoleCheckSkipsBrokenComponents) {
    HoleScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle broken = scene.editor.scene.component;
    scene.SetHole(broken, true);
    scene.SetHole(scene.editor.scene.regionComponent, true);
    int32 quads = 0;
    const auto setQuads = [&](int32 value) noexcept {
        CHECK(scene.editor.GetWorld().With<TerrainComponent>(
            broken, [&](TerrainComponent& component) noexcept {
                quads = math::Max(quads, component.subsectionSizeQuads);
                component.subsectionSizeQuads = value;
            }));
    };
    setQuads(0);
    CHECK(scene.holes.Tick(1) && scene.holes.InvisibleCount() == 1);
    CHECK(scene.editor.EditorWarnings() == 1);
    CHECK(!scene.holes.Tick(2) && scene.editor.EditorWarnings() == 1);
    setQuads(quads);
    CHECK(scene.holes.Tick(3) && scene.holes.InvisibleCount() == 2);
    // 이미 알린 component는 잠깐 볼 수 없었다가 돌아와도 다시 알리지 않는다.
    setQuads(0);
    CHECK(!scene.holes.Tick(4) && scene.holes.InvisibleCount() == 2);
    CHECK(scene.editor.EditorWarnings() == 2);
    setQuads(quads);
    CHECK(!scene.holes.Tick(5) && scene.holes.InvisibleCount() == 2);
    CHECK(scene.editor.EditorErrors() == 0);
    scene.holes.Detach();
    REQUIRE(scene.editor.GetWorld().Shutdown());
}

// 셸 알림의 내용이다. 셸 목록이 없으면 그 알림은 버린다(알림이 목록에 쌓이는 것은 창이 있어야
// 한다).
TEST(TerrainEditor_HoleNoticeContent) {
    const ui::NotificationInfo info = TerrainEditorHoleNotice::MakeInfo();
    CHECK(info.text.SourcePattern() ==
          StringView("Assign a regular, non-engine material to the terrain to see holes created "
                     "with the visibility tool."));
    CHECK(info.expireDuration == TerrainHoleNoticeExpire && info.fireAndForget);
    editor::EditorNotifications notifications;
    TerrainEditorHoleNotice notice(notifications);
    notice.Show();
    notice.Show();
}

} // namespace rocks::test::terrain_editor::hole_check_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
