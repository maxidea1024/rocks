#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <World/WorldTypes.h>

// 스크립트가 돌아온 뒤에 부르기의 시험이다(Docs/Design/EngineRuntime 7.4절 ERD206). 스크립트 진입은
// BeginScriptEntry와 EndScriptEntry로 흉내 낸다.
using namespace rocks;
namespace world_after_script_call_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

struct CallScene {
    CallScene() noexcept : modules(types, allocator) {
        WorldDesc desc;
        desc.name = "Test";
        desc.context = {0x574f524c44ull, 11};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        if (!RegisterWorldTypes(modules)) {
            return;
        }

        auto created = UniquePtr<World>::TryMake(allocator, memory, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~CallScene() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Begin() noexcept {
        return world && world->Initialize().IsOk() && world->BeginPlay().IsOk();
    }

    SystemAllocator allocator;
    test::NFailAllocator memory{allocator};
    TypeRegistry types{allocator};
    ModuleRegistration modules;
    UniquePtr<World> world;
};

// 불린 순서를 적는다.
struct CallLog {
    void Add(char tag) noexcept {
        if (count < 15) {
            text[count++] = tag;
        }
    }

    bool Is(StringView expected) const noexcept {
        return StringView(text, count) == expected;
    }

    char text[16] = {};
    usize count = 0;
};

struct Call {
    static void Run(void* context) noexcept {
        Call& self = *static_cast<Call*>(context);
        self.log->Add(self.tag);
        ++self.runs;
        self.ranInScript = self.world->InScriptEntry();
        // 부른 함수가 스크립트를 부르고 그 안에서 요청을 더한다.
        if (self.next != nullptr) {
            self.world->BeginScriptEntry();
            auto asked = self.world->RunAfterScriptCall(&Run, self.next);
            CHECK(asked.IsOk() && asked.Value());
            self.world->EndScriptEntry();
            // 안쪽 진입의 끝은 부르지 않는다. 이 함수가 돌아간 뒤 바깥이 이어서 부른다.
            self.nextRanInside = self.next != &self && self.next->runs != 0;
        }

        if (self.cancels != nullptr) {
            self.world->CancelAfterScriptCall(self.cancels);
        }
    }

    World* world = nullptr;
    CallLog* log = nullptr;
    char tag = '?';
    Call* next = nullptr;
    Call* cancels = nullptr;
    uint32 runs = 0;
    bool ranInScript = false;
    bool nextRanInside = false;
};

bool Ask(World& world, Call& call) noexcept {
    auto asked = world.RunAfterScriptCall(&Call::Run, &call);
    return asked && asked.Value();
}

} // namespace

// 스크립트가 돌고 있지 않으면 받지 않고 부르지도 않는다.
TEST(WorldAfterScriptCall_RefusesOutsideScripts) {
    CallScene scene;
    REQUIRE(scene.Begin());
    CallLog log;
    Call call{.world = scene.world.Get(), .log = &log, .tag = 'a'};
    auto asked = scene.world->RunAfterScriptCall(&Call::Run, &call);
    REQUIRE(asked);
    CHECK(!asked.Value());
    REQUIRE(scene.world->Tick(Frame));
    CHECK(call.runs == 0);
    REQUIRE(scene.world->Shutdown());
}

// 가장 바깥 진입이 끝날 때 요청 순서로 한 번씩 부른다. 부를 때는 스크립트 안이 아니다.
TEST(WorldAfterScriptCall_RunsOnceAfterTheOutermostCall) {
    CallScene scene;
    REQUIRE(scene.Begin());
    World& world = *scene.world;
    CallLog log;
    Call first{.world = &world, .log = &log, .tag = 'a'};
    Call second{.world = &world, .log = &log, .tag = 'b'};
    world.BeginScriptEntry();
    CHECK(Ask(world, first));
    world.BeginScriptEntry();
    CHECK(Ask(world, second));
    world.EndScriptEntry();
    CHECK(log.Is(""));
    world.EndScriptEntry();
    CHECK(log.Is("ab"));
    CHECK(!first.ranInScript && !second.ranInScript);

    // 다음 진입의 끝은 다시 부르지 않는다.
    world.BeginScriptEntry();
    world.EndScriptEntry();
    REQUIRE(world.Tick(Frame));
    CHECK(log.Is("ab"));
    REQUIRE(world.Shutdown());
}

// 창 밖의 진입이면 미룬 파괴가 먼저다.
TEST(WorldAfterScriptCall_SeesDeferredChanges) {
    CallScene scene;
    REQUIRE(scene.Begin());
    World& world = *scene.world;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    REQUIRE(world.Tick(Frame));
    const ObjectHandle spawned = actor.Value();
    struct Seen {
        static void Run(void* context) noexcept {
            Seen& self = *static_cast<Seen*>(context);
            self.pending = self.world->IsPendingDestroy(self.actor);
        }

        World* world = nullptr;
        ObjectHandle actor = {};
        bool pending = false;
    };

    Seen seen{.world = &world, .actor = spawned};
    world.BeginScriptEntry();
    REQUIRE(world.DestroyActor(spawned));
    auto asked = world.RunAfterScriptCall(&Seen::Run, &seen);
    CHECK(asked.IsOk() && asked.Value());
    CHECK(!world.IsPendingDestroy(spawned));
    world.EndScriptEntry();
    CHECK(seen.pending);
    REQUIRE(world.Shutdown());
}

// 부르는 동안 받은 요청은 그 함수가 돌아간 뒤 같은 자리에서 부른다.
TEST(WorldAfterScriptCall_RunsRequestsMadeWhileRunning) {
    CallScene scene;
    REQUIRE(scene.Begin());
    World& world = *scene.world;
    CallLog log;
    Call third{.world = &world, .log = &log, .tag = 'c'};
    Call first{.world = &world, .log = &log, .tag = 'a', .next = &third};
    Call second{.world = &world, .log = &log, .tag = 'b'};
    world.BeginScriptEntry();
    CHECK(Ask(world, first) && Ask(world, second));
    world.EndScriptEntry();
    CHECK(log.Is("abc"));
    CHECK(!first.nextRanInside);
    REQUIRE(world.Shutdown());
}

// 거둔 요청은 부르지 않는다. 같은 context의 요청은 모두 거두고 다른 것은 남긴다.
TEST(WorldAfterScriptCall_CancelsByContext) {
    CallScene scene;
    REQUIRE(scene.Begin());
    World& world = *scene.world;
    CallLog log;
    Call first{.world = &world, .log = &log, .tag = 'a'};
    Call second{.world = &world, .log = &log, .tag = 'b'};
    world.BeginScriptEntry();
    CHECK(Ask(world, first) && Ask(world, second) && Ask(world, first));
    world.CancelAfterScriptCall(&first);
    world.EndScriptEntry();
    CHECK(log.Is("b"));

    // 부르는 동안 뒤의 요청을 거둔다.
    Call canceller{.world = &world, .log = &log, .tag = 'x', .cancels = &first};
    world.BeginScriptEntry();
    CHECK(Ask(world, canceller) && Ask(world, first) && Ask(world, second));
    world.EndScriptEntry();
    CHECK(log.Is("bxb"));
    CHECK(first.runs == 0);
    world.CancelAfterScriptCall(&first);
    REQUIRE(world.Shutdown());
}

// 끝없이 다시 요청하면 한도에서 멈추고, 남은 것은 그 프레임에 이어서 부른다.
TEST(WorldAfterScriptCall_StopsAtTheLimit) {
    CallScene scene;
    REQUIRE(scene.Begin());
    World& world = *scene.world;
    CallLog log;
    Call loop{.world = &world, .log = &log, .tag = 'l'};
    loop.next = &loop;
    world.BeginScriptEntry();
    CHECK(Ask(world, loop));
    world.EndScriptEntry();
    CHECK(loop.runs == World::MaxAfterScriptCalls);
    loop.next = nullptr;
    REQUIRE(world.Tick(Frame));
    CHECK(loop.runs == World::MaxAfterScriptCalls + 1);
    REQUIRE(world.Tick(Frame));
    CHECK(loop.runs == World::MaxAfterScriptCalls + 1);
    REQUIRE(world.Shutdown());
}

// 할당에 실패하면 받지 않는다. 앞서 받은 것은 그대로다.
TEST(WorldAfterScriptCall_FailsWithoutMemory) {
    CallScene scene;
    REQUIRE(scene.Begin());
    World& world = *scene.world;
    CallLog log;
    Call call{.world = &world, .log = &log, .tag = 'a'};
    world.BeginScriptEntry();
    scene.memory.FailOnAttempt(1);
    auto refused = world.RunAfterScriptCall(&Call::Run, &call);
    scene.memory.DisableFailure();
    CHECK(!refused);
    CHECK(refused.Error() == ErrorCode::OutOfMemory);
    CHECK(Ask(world, call));
    world.EndScriptEntry();
    CHECK(call.runs == 1);
    REQUIRE(world.Shutdown());
}

} // namespace world_after_script_call_tests_file
