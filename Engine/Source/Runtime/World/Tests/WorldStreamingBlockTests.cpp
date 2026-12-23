#include <TestSupport/Test.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>

// 스트리밍을 막고 기다리는 World API 시험이다(Docs/Design/WorldStreaming 4.7.3절). 셀을 기다리는
// 쪽은 WorldStreaming 모듈의 WorldStreamingBlockTests가 본다.
namespace world_streaming_block_tests_file {

namespace {

using namespace rocks;

constexpr double FrameSeconds = 1.0 / 60.0;

struct BlockFixture {
    BlockFixture() noexcept : BlockFixture(Span<const WorldSubsystemType>()) {
    }

    explicit BlockFixture(Span<const WorldSubsystemType> subsystems) noexcept
        : types(allocator), modules(types, allocator) {
        if (!RegisterWorldTypes(modules)) {
            return;
        }

        WorldDesc desc;
        desc.name = "StreamingBlock";
        desc.context = {0x57534254ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.subsystems = subsystems;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created && created.Value()->Initialize()) {
            world = Move(created.Value());
        }
    }

    ~BlockFixture() {
        if (world && world->State() != WorldState::Destroyed) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
        CHECK(types.Shutdown().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
};

// 불린 범위를 적는 기다리는 쪽이다.
struct Blocker {
    static void Run(void* owner, World& world, StreamingBlockScope scope) noexcept {
        Blocker& self = *static_cast<Blocker*>(owner);
        ++self.calls;
        self.scope = scope;
        self.requestSeen = world.RequestedStreamingBlock().HasValue();
        if (self.requestAgain) {
            world.RequestStreamingBlock(StreamingBlockScope::SlowCells);
        }
    }

    uint32 calls = 0;
    StreamingBlockScope scope = StreamingBlockScope::SlowCells;
    bool requestSeen = false;
    bool requestAgain = false;
};

// 프레임 안에서 바로 기다리려 하고, 거절되면 요청한다.
class WaitingSubsystem final : public WorldSubsystem {
public:
    bool IsTickable() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext&) noexcept override {
        ++ticks;
        error = world.BlockTillStreamed(StreamingBlockScope::AllCells).Error();
        world.RequestStreamingBlock(StreamingBlockScope::AllCells);
    }

    uint32 ticks = 0;
    ErrorCode error = ErrorCode::None;
};

bool Requested(const World& world, StreamingBlockScope scope) noexcept {
    const Optional<StreamingBlockScope> requested = world.RequestedStreamingBlock();
    return requested && requested.Value() == scope;
}

} // namespace

TEST(WorldStreamingBlocker_KeepsWidestRequest) {
    BlockFixture fixture;
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    CHECK(!world.RequestedStreamingBlock());
    world.RequestStreamingBlock(StreamingBlockScope::SlowCells);
    CHECK(Requested(world, StreamingBlockScope::SlowCells));
    world.RequestStreamingBlock(StreamingBlockScope::AllCells);
    CHECK(Requested(world, StreamingBlockScope::AllCells));
    world.RequestStreamingBlock(StreamingBlockScope::SlowCells);
    CHECK(Requested(world, StreamingBlockScope::AllCells));

    // 기다리는 쪽이 없으면 요청만 지운다.
    CHECK(world.BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(!world.RequestedStreamingBlock());
}

TEST(WorldStreamingBlocker_CallsBlocker) {
    BlockFixture fixture;
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    Blocker blocker;
    REQUIRE(world.SetStreamingBlocker(&Blocker::Run, &blocker));
    world.RequestStreamingBlock(StreamingBlockScope::SlowCells);
    REQUIRE(world.BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(blocker.calls == 1 && blocker.scope == StreamingBlockScope::AllCells);
    CHECK(!blocker.requestSeen);
    CHECK(!world.RequestedStreamingBlock());

    // 기다리는 동안 새로 온 요청은 남는다.
    blocker.requestAgain = true;
    REQUIRE(world.BlockTillStreamed(StreamingBlockScope::SlowCells));
    CHECK(blocker.scope == StreamingBlockScope::SlowCells);
    CHECK(Requested(world, StreamingBlockScope::SlowCells));

    REQUIRE(world.SetStreamingBlocker(nullptr, nullptr));
    REQUIRE(world.BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(blocker.calls == 2);
}

TEST(WorldStreamingBlocker_AllowsOne) {
    BlockFixture fixture;
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    Blocker first;
    Blocker second;
    REQUIRE(world.SetStreamingBlocker(&Blocker::Run, &first));
    CHECK(world.SetStreamingBlocker(&Blocker::Run, &second).Error() == ErrorCode::AlreadyExists);
    REQUIRE(world.BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(first.calls == 1 && second.calls == 0);
    // 떼면 다른 것을 달 수 있다. 없는 것을 떼도 된다.
    REQUIRE(world.SetStreamingBlocker(nullptr, nullptr));
    REQUIRE(world.SetStreamingBlocker(nullptr, nullptr));
    REQUIRE(world.SetStreamingBlocker(&Blocker::Run, &second));
    REQUIRE(world.BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(second.calls == 1);
}

// World Tick 안에서는 요청만 되고 바로 기다리지 못한다.
TEST(WorldStreamingBlocker_RefusesInsideTick) {
    const WorldSubsystemType subsystems[] = {
        MakeSubsystemType<WorldSubsystem, WaitingSubsystem>("Waiting")};
    BlockFixture fixture{Span<const WorldSubsystemType>(subsystems)};
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    Blocker blocker;
    REQUIRE(world.SetStreamingBlocker(&Blocker::Run, &blocker));
    REQUIRE(world.BeginPlay());
    REQUIRE(world.Tick(FrameSeconds));
    const auto* waiting = world.GetSubsystem<WaitingSubsystem>();
    REQUIRE(waiting != nullptr);
    CHECK(waiting->ticks == 1);
    CHECK(waiting->error == ErrorCode::Busy);
    CHECK(blocker.calls == 0);
    CHECK(Requested(world, StreamingBlockScope::AllCells));
}

TEST(WorldStreamingBlocker_RefusesEndedWorld) {
    BlockFixture fixture;
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Shutdown());
    CHECK(fixture.world->BlockTillStreamed(StreamingBlockScope::AllCells).Error() ==
          ErrorCode::ShuttingDown);
}

} // namespace world_streaming_block_tests_file
