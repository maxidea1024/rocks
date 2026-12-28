#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>

// 읽어 넣는 쪽들이 다 읽었는지 묻는 World API 시험이다(Docs/Design/GameNetworking 6.67절). 셀과
// 레벨 인스턴스의 답은 WorldStreamingLoadSettledTests와 LevelInstanceTests가 본다.
namespace world_load_query_tests_file {

namespace {

using namespace rocks;

struct Fixture {
    Fixture() noexcept : types(allocator), modules(types, allocator) {
        if (!RegisterWorldTypes(modules)) {
            return;
        }

        WorldDesc desc;
        desc.name = "LoadQuery";
        desc.context = {0x574c5154ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created && created.Value()->Initialize()) {
            world = Move(created.Value());
        }
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
        CHECK(types.Shutdown().IsOk());
    }

    // DescribeUnsettledLoads가 이 글을 쓰는지다.
    bool Describes(StringView expected) noexcept {
        StringBuilder<256> text(allocator);
        CHECK(world->DescribeUnsettledLoads(text));
        return text.View() == expected;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
};

// 읽어 넣는 쪽이다.
struct Loader {
    static bool Answer(void* owner, World& world, StringBuilderBase* waiting) noexcept {
        Loader& self = *static_cast<Loader*>(owner);
        ++self.calls;
        if (self.onAsk != nullptr) {
            self.onAsk(self, world);
        }

        if (!self.settled && waiting != nullptr) {
            waiting->Append(self.text);
        }

        return self.settled;
    }

    static bool Other(void*, World&, StringBuilderBase*) noexcept {
        return true;
    }

    bool settled = true;
    StringView text;
    uint32 calls = 0;
    void (*onAsk)(Loader& self, World& world) noexcept = nullptr;
};

} // namespace

TEST(WorldLoadQuery_SettlesWhenEveryLoaderHas) {
    Fixture fixture;
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    CHECK((world.IsLoadSettled() && fixture.Describes("")));

    Loader first;
    Loader second;
    REQUIRE(world.AddLoadQuery(&Loader::Answer, &first));
    REQUIRE(world.AddLoadQuery(&Loader::Answer, &second));
    CHECK((world.IsLoadSettled() && fixture.Describes("")));
    CHECK((first.calls == 2 && second.calls == 2));

    second.settled = false;
    second.text = "2 cells";
    CHECK((!world.IsLoadSettled() && fixture.Describes("2 cells")));
    first.settled = false; // 무엇을 기다리는지 말하지 않는다
    CHECK((!world.IsLoadSettled() && fixture.Describes("levels; 2 cells")));

    // 끝난 뒤에도 다시 읽을 것이 생길 수 있다.
    first.settled = true;
    second.settled = true;
    CHECK(world.IsLoadSettled());
    first.settled = false;
    CHECK(!world.IsLoadSettled());
    REQUIRE(world.RemoveLoadQuery(&Loader::Answer, &first));
    CHECK((world.IsLoadSettled() && fixture.Describes("")));
}

TEST(WorldLoadQuery_RegistersEachLoaderOnce) {
    Fixture fixture;
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    Loader first;
    Loader second;
    CHECK(world.AddLoadQuery(nullptr, &first).Error() == ErrorCode::InvalidArgument);
    CHECK(world.RemoveLoadQuery(&Loader::Answer, &first).Error() == ErrorCode::NotFound);
    REQUIRE(world.AddLoadQuery(&Loader::Answer, &first));
    CHECK(world.AddLoadQuery(&Loader::Answer, &first).Error() == ErrorCode::AlreadyExists);
    // 함수와 주인이 둘 다 같아야 같은 것이다.
    REQUIRE(world.AddLoadQuery(&Loader::Answer, &second));
    REQUIRE(world.AddLoadQuery(&Loader::Other, &first));
    CHECK(world.RemoveLoadQuery(&Loader::Other, &second).Error() == ErrorCode::NotFound);
    REQUIRE(world.RemoveLoadQuery(&Loader::Answer, &first));
    first.settled = false;
    CHECK((world.IsLoadSettled() && first.calls == 0 && second.calls == 1));
}

// 답하는 동안에는 더하거나 빼지 못하고, 다시 물으면 아직이라고 한다.
TEST(WorldLoadQuery_AnswersMayNotChangeTheList) {
    Fixture fixture;
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    Loader loader;
    loader.onAsk = [](Loader& self, World& asked) noexcept {
        CHECK(asked.AddLoadQuery(&Loader::Other, &self).Error() == ErrorCode::Busy);
        CHECK(asked.RemoveLoadQuery(&Loader::Answer, &self).Error() == ErrorCode::Busy);
        CHECK(!asked.IsLoadSettled());
        SystemAllocator allocator;
        StringBuilder<64> text(allocator);
        CHECK((asked.DescribeUnsettledLoads(text) && text.IsEmpty()));
    };
    REQUIRE(world.AddLoadQuery(&Loader::Answer, &loader));
    CHECK((world.IsLoadSettled() && loader.calls == 1));
    CHECK((fixture.Describes("") && loader.calls == 2));
    loader.onAsk = nullptr;
    CHECK(world.RemoveLoadQuery(&Loader::Answer, &loader));
}

} // namespace world_load_query_tests_file
