#include <AssetRuntime/AssetDiagnosticCode.h>
#include <PrefabEditor/PrefabApplyPlan.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.h>
#include "PrefabSaveTestScene.h"

// prefab 저장이 native 편집 데이터를 가진 객체를 거부하는지 본다(Docs/Design/LevelPackage/
// 07-ComponentData.ko.md 7.3절, Docs/Design/Foliage 8.4절). prefab 패키지는 지형의 높이나 칠한
// 식생을 담지 않으므로, 받으면 저장한 뒤에야 사라진 것을 안다.
namespace rocks::prefab_placement_test::native_edit_data_file {

namespace {

using namespace save_test;
using world_fixture::NativePayloadComponent;
using world_fixture::NativeSubobjectActor;

// actor의 part가 아무 byte도 쓰지 않게(빈 데이터) 하거나 되돌린다.
void SetPartEmpty(SaveScene& save, ObjectHandle actor, bool empty) noexcept {
    ObjectHandle part{};
    REQUIRE(save.side.world->With<NativeSubobjectActor>(
        actor, [&](NativeSubobjectActor& value) noexcept { part = value.part.Handle(); }));
    REQUIRE(save.side.world->With<NativePayloadComponent>(
        part, [&](NativePayloadComponent& value) noexcept { value.writeEmpty = empty; }));
}

} // namespace

// 본문 Actor 아래 컴포넌트에 데이터가 있으면 거부하고 패키지는 그대로다. 비어 있으면 저장한다.
TEST(PrefabEditing_SaveRefusesNativeEditDataInBody) {
    SaveScene save("prefab-save-native-body");
    REQUIRE(save.ready);
    const ObjectHandle plain = save.Spawn<SaveActor>();
    const ObjectHandle native = save.Spawn<NativeSubobjectActor>();
    const ObjectHandle roots[] = {plain, native};
    SetPartEmpty(save, native, false);
    CheckRefused(save, save.Input({}, roots), OuterId, ErrorCode::Unsupported,
                 AssetDiagnosticCode::PrefabUnsaveableNode, "native edit data in the body");
    SetPartEmpty(save, native, true);
    CHECK(save.Save(save.Input({}, roots)));
}

// 원형에는 데이터가 없어도 놓은 인스턴스에서 생겼으면 바깥 prefab에 담을 때 거부한다.
TEST(PrefabEditing_SaveRefusesNativeEditDataInNested) {
    SaveScene save("prefab-save-native-nested");
    REQUIRE(save.ready && save.NewPrefab(LinkId, LinkPath));
    const ObjectHandle source = save.Spawn<NativeSubobjectActor>();
    SetPartEmpty(save, source, true);
    const ObjectHandle roots[] = {source};
    REQUIRE(save.Save(save.Input({}, roots), LinkId));

    auto nested = save.Place(FirstInstance, LinkId, At(0.0, 0.0, 0.0));
    REQUIRE(nested);
    ObjectHandle placed{};
    REQUIRE(save.side.world->With<Level>(save.side.level, [&](Level& level) noexcept {
        for (const ObjectHandle actor : level.SpawnedActors()) {
            placed = actor.IsNull() ? placed : actor;
        }
    }));
    REQUIRE(!placed.IsNull());
    const PrefabInstanceId ids[] = {nested.Value()};
    SetPartEmpty(save, placed, false);
    CheckRefused(save, save.Input(ids), OuterId, ErrorCode::Unsupported,
                 AssetDiagnosticCode::PrefabUnsaveableNode,
                 "native edit data in a nested instance");
    SetPartEmpty(save, placed, true);
    CHECK(save.Save(save.Input(ids)));
}

// variant로 저장하는 인스턴스도 같다. 원형에 올리는 준비도 거부한다.
TEST(PrefabEditing_SaveRefusesNativeEditDataInVariant) {
    SaveScene save("prefab-save-native-variant");
    REQUIRE(save.ready && save.NewPrefab(LinkId, LinkPath));
    const ObjectHandle source = save.Spawn<NativeSubobjectActor>();
    SetPartEmpty(save, source, true);
    const ObjectHandle roots[] = {source};
    REQUIRE(save.Save(save.Input({}, roots), LinkId));

    auto instance = save.Place(PrefabVariantEditGuid(FixedId(OuterId)), LinkId, Transform{});
    REQUIRE(instance);
    ObjectHandle placed{};
    REQUIRE(save.side.world->With<Level>(save.side.level, [&](Level& level) noexcept {
        for (const ObjectHandle actor : level.SpawnedActors()) {
            placed = actor.IsNull() ? placed : actor;
        }
    }));
    REQUIRE(!placed.IsNull());
    PrefabSaveInput input = save.Input({});
    input.variant = instance.Value();
    SetPartEmpty(save, placed, false);
    PrefabApplyPlan plan(save.scene.env.allocator);
    AssetDiagnostic failure;
    CHECK(SaveErrorOf(PlanPrefabApply(*save.side.prefabs, instance.Value(), PrefabApplyPlanInput{},
                                      plan, nullptr, &failure)) == ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::PrefabUnsaveableNode);
    CheckRefused(save, input, OuterId, ErrorCode::Unsupported,
                 AssetDiagnosticCode::PrefabUnsaveableNode, "native edit data in a variant");
    SetPartEmpty(save, placed, true);
    CHECK(save.Save(input));
}

} // namespace rocks::prefab_placement_test::native_edit_data_file
