#include <Core/Memory/SystemAllocator.h>
#include <Engine/Engine.h>
#include <TestSupport/Test.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// World Tick 동안 요청한 스트리밍 기다리기를 엔진이 그 프레임에 처리하는 시험이다
// (Docs/Design/WorldStreaming 4.7.3절).
using namespace rocks;
namespace engine_streaming_block_tests_file {

namespace {

// Tick에서 기다리기를 요청하고, 기다리는 쪽이 되어 불린 것을 적는다.
class BlockingSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World& world) noexcept override {
        return world.SetStreamingBlocker(&OnBlock, this);
    }

    void Deinitialize(World& world) noexcept override {
        (void)world.SetStreamingBlocker(nullptr, nullptr);
    }

    bool IsTickable() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext&) noexcept override {
        ++ticks;
        if (requestInTick) {
            requestInTick = false;
            world.RequestStreamingBlock(StreamingBlockScope::AllCells);
            callsAtRequest = calls;
        }
    }

    static void OnBlock(void* owner, World& world, StreamingBlockScope scope) noexcept {
        BlockingSubsystem& self = *static_cast<BlockingSubsystem*>(owner);
        ++self.calls;
        self.scope = scope;
        self.ticksAtBlock = self.ticks;
        self.inFrame = self.engine != nullptr && self.engine->IsInFrame();
        if (self.requestInBlock) {
            self.requestInBlock = false;
            world.RequestStreamingBlock(StreamingBlockScope::SlowCells);
        }

        if (self.destroyed != nullptr) {
            World* target = self.destroyed;
            self.destroyed = nullptr;
            CHECK(self.engine->DestroyWorld(target));
        }
    }

    Engine* engine = nullptr;
    // 다음에 불릴 때 엔진에서 없앨 World다.
    World* destroyed = nullptr;
    bool requestInTick = false;
    bool requestInBlock = false;
    uint32 ticks = 0;
    uint32 calls = 0;
    uint32 callsAtRequest = 0;
    uint32 ticksAtBlock = 0;
    StreamingBlockScope scope = StreamingBlockScope::SlowCells;
    bool inFrame = false;
};

struct BlockEngine {
    BlockEngine() noexcept : engine(allocator) {
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        ready = engine.Initialize(config).IsOk();
    }

    ~BlockEngine() {
        if (ready) {
            CHECK(engine.Shutdown());
        }
    }

    World* Create(const char* name) noexcept {
        static const WorldSubsystemType subsystems[] = {
            MakeSubsystemType<WorldSubsystem, BlockingSubsystem>("Blocking")};
        WorldCreateDesc desc;
        desc.name = name;
        desc.subsystems = subsystems;
        auto world = engine.CreateWorld(desc);
        if (!world) {
            return nullptr;
        }

        world.Value()->GetSubsystem<BlockingSubsystem>()->engine = &engine;
        return world.Value();
    }

    SystemAllocator allocator;
    Engine engine;
    bool ready = false;
};

} // namespace

TEST(EngineStreamingBlock_RunsAfterWorldTickOfSameFrame) {
    BlockEngine host;
    REQUIRE(host.ready);
    World* world = host.Create("Blocking");
    REQUIRE(world != nullptr);
    BlockingSubsystem& blocking = *world->GetSubsystem<BlockingSubsystem>();
    REQUIRE(host.engine.RunFrame());
    CHECK(blocking.ticks == 1 && blocking.calls == 0);

    blocking.requestInTick = true;
    REQUIRE(host.engine.RunFrame());
    // 요청한 Tick이 끝난 뒤에 불렸다.
    CHECK(blocking.calls == 1 && blocking.callsAtRequest == 0);
    CHECK(blocking.ticksAtBlock == 2);
    CHECK(blocking.scope == StreamingBlockScope::AllCells);
    CHECK(blocking.inFrame);
    CHECK(!world->RequestedStreamingBlock());
    REQUIRE(host.engine.RunFrame());
    CHECK(blocking.calls == 1);
}

// 프레임 사이의 요청은 다음 프레임이, 기다리는 동안의 요청은 그다음 프레임이 처리한다.
TEST(EngineStreamingBlock_KeepsLaterRequests) {
    BlockEngine host;
    REQUIRE(host.ready);
    World* world = host.Create("Blocking");
    REQUIRE(world != nullptr);
    BlockingSubsystem& blocking = *world->GetSubsystem<BlockingSubsystem>();
    world->RequestStreamingBlock(StreamingBlockScope::AllCells);
    CHECK(blocking.calls == 0);
    blocking.requestInBlock = true;
    REQUIRE(host.engine.RunFrame());
    CHECK(blocking.calls == 1);
    CHECK(world->RequestedStreamingBlock());
    REQUIRE(host.engine.RunFrame());
    CHECK(blocking.calls == 2 && blocking.scope == StreamingBlockScope::SlowCells);
    CHECK(!world->RequestedStreamingBlock());
}

// 기다리는 동안 없앤 World는 목록을 다 돈 뒤에 사라지고, 없앨 World의 요청은 처리하지 않는다.
TEST(EngineStreamingBlock_SurvivesWorldDestruction) {
    BlockEngine host;
    REQUIRE(host.ready);
    World* first = host.Create("First");
    World* second = host.Create("Second");
    REQUIRE(first != nullptr && second != nullptr);
    REQUIRE(host.engine.WorldCount() == 2);
    first->GetSubsystem<BlockingSubsystem>()->destroyed = second;
    first->RequestStreamingBlock(StreamingBlockScope::AllCells);
    second->RequestStreamingBlock(StreamingBlockScope::AllCells);
    second->GetSubsystem<BlockingSubsystem>()->destroyed = first;
    REQUIRE(host.engine.RunFrame());
    REQUIRE(host.engine.RunFrame());
    // 둘째가 불렸다면 첫째도 없앴을 것이다.
    CHECK(host.engine.WorldCount() == 1);
    CHECK(first->GetSubsystem<BlockingSubsystem>()->calls == 1);

    first->GetSubsystem<BlockingSubsystem>()->destroyed = first;
    first->RequestStreamingBlock(StreamingBlockScope::AllCells);
    REQUIRE(host.engine.RunFrame());
    REQUIRE(host.engine.RunFrame());
    CHECK(host.engine.WorldCount() == 0);
}

} // namespace engine_streaming_block_tests_file
