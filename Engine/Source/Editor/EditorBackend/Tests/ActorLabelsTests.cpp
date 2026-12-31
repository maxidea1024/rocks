#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/ActorLabels.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/World.h>

// 겹치지 않는 Actor label의 시험이다(Docs/Design/RocksStrata 36.3절 15): 끝 숫자, 대소문자, ignore,
// 파괴 대기, 9자리, 상한, 빈 label은 타입 이름, 앞 0, 처음 비는 번호.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace actor_labels_tests_file {

using editor::MakeUniqueActorLabel;

namespace {

constexpr double LabelFrameSeconds = 1.0 / 60.0;

// 편집 World 하나다.
struct LabelWorld {
    LabelWorld() noexcept : types(allocator), modules(types, allocator) {
        WorldDesc desc;
        desc.name = "ActorLabels";
        desc.context = {0x4C4142454Cull, 1u};
        desc.timeStep = {LabelFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        if (!RegisterWorldTypes(modules)) {
            return;
        }

        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
            ready = world->Initialize().IsOk();
        }
    }

    ~LabelWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    ObjectHandle Spawn(StringView label) noexcept {
        auto spawned = world->SpawnActor<Actor>();
        if (!spawned) {
            return {};
        }

        auto named = world->With<Actor>(
            spawned.Value(), [&](Actor& value) noexcept { return value.SetLabel(label); });
        return named ? spawned.Value() : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace

TEST(ActorLabels_FindsVacantName) {
    LabelWorld fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle light = fixture.Spawn("PointLight");
    REQUIRE(!fixture.Spawn("Light5").IsNull());
    REQUIRE(!fixture.Spawn("Box").IsNull());
    REQUIRE(!fixture.Spawn("Box2").IsNull());
    REQUIRE(!fixture.Spawn("A1234567890").IsNull());
    REQUIRE(!light.IsNull());
    World& world = *fixture.world;
    String label(fixture.allocator);

    // 비어 있으면 그대로다.
    REQUIRE(MakeUniqueActorLabel(world, "Lamp", {}, label));
    CHECK(label.View() == "Lamp");
    // 겹치면 끝 숫자가 없을 때 2부터다(UE SetActorLabelUnique).
    REQUIRE(MakeUniqueActorLabel(world, "PointLight", {}, label));
    CHECK(label.View() == "PointLight2");
    // 비교는 ASCII 대소문자 무시다(철자는 base를 따른다).
    REQUIRE(MakeUniqueActorLabel(world, "pointlight", {}, label));
    CHECK(label.View() == "pointlight2");
    // 끝 숫자가 있으면 그 다음부터다.
    REQUIRE(MakeUniqueActorLabel(world, "Light5", {}, label));
    CHECK(label.View() == "Light6");
    // 다음 번호도 겹치면 더 올린다.
    REQUIRE(MakeUniqueActorLabel(world, "Box", {}, label));
    CHECK(label.View() == "Box3");
    // ignore의 label은 겹침으로 보지 않는다(이름 바꾸기의 자기 자신).
    REQUIRE(MakeUniqueActorLabel(world, "PointLight", light, label));
    CHECK(label.View() == "PointLight");
    // 끝 숫자가 9자리를 넘으면 숫자가 없는 것으로 보고 뒤에 붙인다.
    REQUIRE(MakeUniqueActorLabel(world, "A1234567890", {}, label));
    CHECK(label.View() == "A12345678902");

    // 파괴 대기 Actor의 label은 겹침이 아니다.
    REQUIRE(world.DestroyActor(light));
    REQUIRE(MakeUniqueActorLabel(world, "PointLight", {}, label));
    CHECK(label.View() == "PointLight");

    // 빈 base·상한을 넘는 결과는 InvalidArgument이고 out은 비어 있다.
    auto empty = MakeUniqueActorLabel(world, "", {}, label);
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
    CHECK(label.View().IsEmpty());
    char text[Actor::MaxLabelBytes] = {};
    for (char& at : text) {
        at = 'a';
    }

    const StringView full(text, Actor::MaxLabelBytes);
    REQUIRE(!fixture.Spawn(full).IsNull());
    auto tooLong = MakeUniqueActorLabel(world, full, {}, label);
    REQUIRE(!tooLong);
    CHECK(tooLong.Error() == ErrorCode::InvalidArgument);
    CHECK(label.View().IsEmpty());
}

TEST(ActorLabels_SeesShownNames) {
    LabelWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    // label 없는 PointLight는 Outliner에 타입 이름으로 보이므로 겹침이다(UE GetActorLabel(true)).
    auto unnamed = world.SpawnActor<PointLight>();
    REQUIRE(unnamed);
    REQUIRE(!fixture.Spawn("Lamp02").IsNull());
    REQUIRE(!fixture.Spawn("Lamp").IsNull());
    REQUIRE(!fixture.Spawn("Light05").IsNull());
    REQUIRE(!fixture.Spawn("Crate").IsNull());
    REQUIRE(!fixture.Spawn("Crate3").IsNull());
    String label(fixture.allocator);

    REQUIRE(MakeUniqueActorLabel(world, "PointLight", {}, label));
    CHECK(label.View() == "PointLight2");
    // 앞 0 있는 숫자는 만들 이름(앞 0 없음)과 다르다.
    REQUIRE(MakeUniqueActorLabel(world, "Lamp", {}, label));
    CHECK(label.View() == "Lamp2");
    // 끝 숫자의 앞 0은 값으로 읽는다(UE Atoi — "Light05" 다음은 "Light6").
    REQUIRE(MakeUniqueActorLabel(world, "Light05", {}, label));
    CHECK(label.View() == "Light6");
    // 처음 비는 번호다(뒤 번호가 있어도 앞이 비면 그것).
    REQUIRE(MakeUniqueActorLabel(world, "Crate", {}, label));
    CHECK(label.View() == "Crate2");
}

// 화면에 보이는 이름은 label이고, 비었으면 타입 이름이다.
TEST(ActorLabels_ReadsDisplayName) {
    LabelWorld fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const ObjectHandle hero = fixture.Spawn("Hero");
    auto unnamed = world.SpawnActor<PointLight>();
    REQUIRE(!hero.IsNull() && unnamed);
    String name(fixture.allocator);
    REQUIRE(editor::ReadActorDisplayName(world, hero, name));
    CHECK(name.View() == "Hero");
    REQUIRE(editor::ReadActorDisplayName(world, unnamed.Value(), name));
    CHECK(name.View() == "PointLight");
    CHECK(!editor::ReadActorDisplayName(world, {}, name) && name.View().IsEmpty());
}

} // namespace actor_labels_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
