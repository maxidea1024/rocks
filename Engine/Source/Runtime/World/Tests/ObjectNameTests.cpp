#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/ObjectName.h>
#include <World/World.h>

// 진단 글과 콘솔 명령이 쓰는 객체 이름의 시험이다.
namespace rocks::test::object_name_tests_file {

namespace {

struct NameWorld {
    NameWorld() noexcept : types(allocator), modules(types, allocator), names(allocator) {
        const bool registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "ObjectNames";
        desc.context = {0x4f424a4eull, 1};
        desc.objects.names = &names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
            ready = registered && world->Initialize().IsOk() && world->BeginPlay().IsOk();
        }
    }

    ~NameWorld() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown());
    }

    ObjectHandle Spawn() noexcept {
        const auto actor = world->SpawnActor<Actor>();
        return actor ? actor.Value() : ObjectHandle();
    }

    // object의 이름이 format의 {}에 그 번호를 넣은 것과 같은지다.
    bool IsNamed(ObjectHandle object, StringView format) noexcept {
        StringBuilder<> name(allocator);
        AppendObjectName(*world, object, name);
        StringBuilder<> expected(allocator);
        expected.AppendFormat(format, object.slot);
        return name.View() == expected.View();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace

// 이름의 글을 붙인다. None도 글이 있다.
TEST(ObjectName_AppendsNameText) {
    NameWorld scene;
    REQUIRE(scene.ready);
    const auto guard = scene.names.TryIntern("Guard");
    REQUIRE(guard);
    StringBuilder<> text(scene.allocator);
    text.Append("name: ");
    AppendNameText(*scene.world, guard.Value(), text);
    text.Append(", ");
    AppendNameText(*scene.world, Name(), text);
    CHECK(text.View() == "name: Guard, None");
}

TEST(ObjectName_ParsesActorNames) {
    const Optional<ActorName> full = ActorName::Parse("Hero#12");
    REQUIRE(full.HasValue());
    CHECK(full.Value().type == "Hero");
    CHECK(full.Value().slot.HasValue() && full.Value().slot.Value() == 12);
    const Optional<ActorName> number = ActorName::Parse("#7");
    REQUIRE(number.HasValue());
    CHECK(number.Value().type.IsEmpty() && number.Value().slot.Value() == 7);
    const Optional<ActorName> type = ActorName::Parse("rocks::Hero");
    REQUIRE(type.HasValue());
    CHECK(type.Value().type == "rocks::Hero" && !type.Value().slot.HasValue());
    CHECK(!ActorName::Parse("Hero#").HasValue());
    CHECK(!ActorName::Parse("Hero#x").HasValue());
    CHECK(!ActorName::Parse("Hero#-1").HasValue());
    CHECK(ShortTypeName("rocks::game::Hero") == "Hero" && ShortTypeName("Hero") == "Hero");
}

TEST(ObjectName_FindsNamedActors) {
    NameWorld scene;
    REQUIRE(scene.ready);
    const ObjectHandle first = scene.Spawn();
    const ObjectHandle second = scene.Spawn();
    CHECK(scene.IsNamed(first, "Actor#{}") && scene.IsNamed({}, "none"));

    const auto count = [&](StringView text) noexcept {
        const Optional<ActorName> name = ActorName::Parse(text);
        Array<ObjectHandle> found(scene.allocator);
        return name.HasValue() && FindNamedActors(*scene.world, name.Value(), found) ? found.Size()
                                                                                     : usize{0};
    };
    // World가 스스로 만든 Actor가 있을 수 있으므로 차이로 센다.
    const usize actors = count("actor");
    CHECK(actors >= 2 && count("rocks::Actor") == actors && count("Hero") == 0);
    StringBuilder<> name(scene.allocator);
    name.AppendFormat("#{}", second.slot);
    CHECK(count(name.View()) == 1);

    // 파괴를 요청한 Actor는 찾지 않는다. 사라지면 이름이 바뀐다.
    REQUIRE(scene.world->DestroyActor(second));
    CHECK(count(name.View()) == 0 && count("Actor") == actors - 1);
    REQUIRE(scene.world->Tick(1.0 / 60.0));
    CHECK(scene.IsNamed(second, "gone#{}"));

    StringBuilder<> choices(scene.allocator);
    AppendActorChoices(*scene.world, "Actor", Span<const ObjectHandle>(&first, 1), choices);
    StringBuilder<> expected(scene.allocator);
    expected.AppendFormat("more than one Actor matches \"Actor\", so choose one of these:\n"
                          "  Actor#{}\n",
                          first.slot);
    CHECK(choices.View() == expected.View());
}

} // namespace rocks::test::object_name_tests_file
