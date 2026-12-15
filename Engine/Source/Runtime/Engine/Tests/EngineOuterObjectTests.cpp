#include <Core/Memory/SystemAllocator.h>
#include <Engine/Engine.h>
#include <TestSupport/Test.h>
#include <string.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// Engine 바깥 창의 계약 키와 World 끝 통지 시험이다(Docs/Design/EngineRuntime 16.7절,
// Docs/Design/ScriptRuntime/34-EI6e.ko.md e-D2·e-D7·e3-D2–D6): 계약 키 객체 찾기(Subsystem 키는
// Base 포인터, 계약 키는 적은 Subsystem의 객체, 초기화 중·정리 중 null), 중복·Subsystem 키와 같음·
// null 키 거부, OnWorldDestroyed 순서(client 다음, 저장소 해제 전)와 생성 실패 경로의 통지.
using namespace rocks;
namespace engine_outer_object_tests_file {

namespace {

// 계약 키 타입이다(Subsystem이 아닌 객체).
struct OuterToken {
    int value = 0;
};

struct OtherToken {
    int value = 0;
};

// 시험이 보는 상태다(시험마다 Reset).
struct OuterProbe {
    bool contractSeenAtInitialize = true;
    bool contractSeenAtDeinitialize = true;
    uint32 deinitialized = 0;
    // OnWorldDestroyed 기록이다("client:<World>" 또는 "subsystem:<World>").
    char events[8][32] = {};
    uint32 eventCount = 0;
    bool destroyedStateSeen = true;

    void Reset() noexcept {
        *this = OuterProbe{};
    }

    void Note(const char* layer, StringView world) noexcept {
        if (eventCount < 8) {
            const usize layerBytes = strlen(layer);
            usize at = 0;
            for (; at < layerBytes && at < 20; ++at) {
                events[eventCount][at] = layer[at];
            }

            events[eventCount][at++] = ':';
            for (usize index = 0; index < world.ByteCount() && at < 31; ++index) {
                events[eventCount][at++] = world.Data()[index];
            }

            events[eventCount][at] = 0;
            ++eventCount;
        }
    }
};

OuterProbe probe;
OuterToken token;

// OuterToken 계약 키를 내놓는 Subsystem이다.
class TokenOfferer final : public EngineSubsystem {
public:
    Result<void> Initialize(Engine& engine) noexcept override {
        // 계약 키는 Subsystem 초기화가 모두 끝난 뒤에 보인다(e3-D3).
        probe.contractSeenAtInitialize =
            engine.FindOuterObject(SubsystemKeyOf<OuterToken>()) != nullptr;
        return Result<void>::Success();
    }

    void Deinitialize(Engine& engine) noexcept override {
        probe.contractSeenAtDeinitialize =
            engine.FindOuterObject(SubsystemKeyOf<OuterToken>()) != nullptr;
        ++probe.deinitialized;
    }

    Span<const SubsystemKey> OuterObjectKeys() const noexcept override {
        static const SubsystemKey keys[] = {SubsystemKeyOf<OuterToken>()};
        return keys;
    }

    void* FindOuterObject(SubsystemKey key) noexcept override {
        return key == SubsystemKeyOf<OuterToken>() ? &token : nullptr;
    }

    void OnWorldDestroyed(Engine&, World& world) noexcept override {
        probe.Note("subsystem", world.Name());
        probe.destroyedStateSeen =
            probe.destroyedStateSeen && world.State() == WorldState::Destroyed;
    }
};

// 같은 키를 또 내놓는 Subsystem이다(중복 거부).
class SecondTokenOfferer final : public EngineSubsystem {
public:
    void Deinitialize(Engine&) noexcept override {
        ++probe.deinitialized;
    }

    Span<const SubsystemKey> OuterObjectKeys() const noexcept override {
        static const SubsystemKey keys[] = {SubsystemKeyOf<OuterToken>()};
        return keys;
    }
};

// TokenOfferer의 Subsystem 키를 계약 키로 내놓는 Subsystem이다(거부).
class SubsystemKeyOfferer final : public EngineSubsystem {
public:
    Span<const SubsystemKey> OuterObjectKeys() const noexcept override {
        static const SubsystemKey keys[] = {SubsystemKeyOf<TokenOfferer>()};
        return keys;
    }
};

// 한 Subsystem이 같은 키를 두 번 적는다(거부).
class TwiceOfferer final : public EngineSubsystem {
public:
    Span<const SubsystemKey> OuterObjectKeys() const noexcept override {
        static const SubsystemKey keys[] = {SubsystemKeyOf<OtherToken>(),
                                            SubsystemKeyOf<OtherToken>()};
        return keys;
    }
};

// null 키를 적는다(거부).
class NullOfferer final : public EngineSubsystem {
public:
    Span<const SubsystemKey> OuterObjectKeys() const noexcept override {
        static const SubsystemKey keys[] = {nullptr};
        return keys;
    }
};

// World 창으로 계약 키를 찾는 World Subsystem이다.
class TokenLookupWorldSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World& world) noexcept override {
        found = world.FindOuterSubsystem(SubsystemKeyOf<OuterToken>());
        return Result<void>::Success();
    }

    static inline void* found = nullptr;
};

// Initialize가 실패하는 World Subsystem이다(생성 실패 경로).
class FailingInitWorldSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World&) noexcept override {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }
};

// World 끝 통지를 기록하는 client다.
class RecordingClient final : public EngineClient {
public:
    void OnWorldDestroyed(Engine&, World& world) noexcept override {
        probe.Note("client", world.Name());
    }
};

EngineConfig OuterConfig(Span<const EngineSubsystemType> subsystems) noexcept {
    EngineConfig config;
    config.modules = &test::ProcessModules();
    config.subsystems = subsystems;
    config.fixedFrameDeltaSeconds = 1.0 / 60.0;
    return config;
}

bool EventIs(uint32 index, const char* text) noexcept {
    return index < probe.eventCount && strcmp(probe.events[index], text) == 0;
}

} // namespace

// 계약 키는 적은 Subsystem의 객체이고 Subsystem 키는 Base 포인터다. Engine 기본 창(GameInstance
// 없는 World)도 계약 키를 본다(e3-D2). Subsystem 초기화 중·정리 중에는 계약 키가 보이지 않는다.
TEST(Engine_OuterObjectKeysFindContractObjects) {
    probe.Reset();
    TokenLookupWorldSubsystem::found = nullptr;
    SystemAllocator allocator;
    {
        const EngineSubsystemType subsystems[] = {
            MakeSubsystemType<EngineSubsystem, TokenOfferer>("TokenOfferer")};
        Engine engine(allocator);
        REQUIRE(engine.Initialize(OuterConfig(subsystems)));
        CHECK(!probe.contractSeenAtInitialize);
        CHECK(engine.FindOuterObject(SubsystemKeyOf<OuterToken>()) == &token);
        CHECK(
            engine.FindOuterObject(SubsystemKeyOf<TokenOfferer>()) ==
            static_cast<void*>(static_cast<EngineSubsystem*>(engine.GetSubsystem<TokenOfferer>())));
        CHECK(engine.FindOuterObject(SubsystemKeyOf<OtherToken>()) == nullptr);

        const WorldSubsystemType worldSubsystems[] = {
            MakeSubsystemType<WorldSubsystem, TokenLookupWorldSubsystem>("TokenLookup")};
        WorldCreateDesc desc;
        desc.name = "Main";
        desc.subsystems = worldSubsystems;
        REQUIRE(engine.CreateWorld(desc));
        CHECK(TokenLookupWorldSubsystem::found == &token);
        REQUIRE(engine.Shutdown());
        CHECK(!probe.contractSeenAtDeinitialize);
        CHECK(engine.FindOuterObject(SubsystemKeyOf<OuterToken>()) == nullptr);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 같은 계약 키 둘·Subsystem 키와 같은 계약 키·한 Subsystem의 같은 키 두 번은 AlreadyExists, null
// 키는 InvalidArgument로 초기화가 실패하고 초기화한 Subsystem을 정리한다(e3-D4).
TEST(Engine_OuterObjectKeyConflictsFailInitialization) {
    SystemAllocator allocator;
    {
        probe.Reset();
        const EngineSubsystemType duplicate[] = {
            MakeSubsystemType<EngineSubsystem, TokenOfferer>("TokenOfferer"),
            MakeSubsystemType<EngineSubsystem, SecondTokenOfferer>("SecondTokenOfferer")};
        Engine engine(allocator);
        const auto initialized = engine.Initialize(OuterConfig(duplicate));
        REQUIRE(!initialized);
        CHECK(initialized.Error() == ErrorCode::AlreadyExists);
        CHECK(engine.State() == EngineState::Failed);
        CHECK(probe.deinitialized == 2);
    }

    {
        const EngineSubsystemType sameAsSubsystem[] = {
            MakeSubsystemType<EngineSubsystem, TokenOfferer>("TokenOfferer"),
            MakeSubsystemType<EngineSubsystem, SubsystemKeyOfferer>("SubsystemKeyOfferer")};
        Engine engine(allocator);
        const auto initialized = engine.Initialize(OuterConfig(sameAsSubsystem));
        REQUIRE(!initialized);
        CHECK(initialized.Error() == ErrorCode::AlreadyExists);
    }

    {
        const EngineSubsystemType twice[] = {
            MakeSubsystemType<EngineSubsystem, TwiceOfferer>("TwiceOfferer")};
        Engine engine(allocator);
        const auto initialized = engine.Initialize(OuterConfig(twice));
        REQUIRE(!initialized);
        CHECK(initialized.Error() == ErrorCode::AlreadyExists);
    }

    {
        const EngineSubsystemType null[] = {
            MakeSubsystemType<EngineSubsystem, NullOfferer>("NullOfferer")};
        Engine engine(allocator);
        const auto initialized = engine.Initialize(OuterConfig(null));
        REQUIRE(!initialized);
        CHECK(initialized.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// World 끝 통지는 client 다음 Engine Subsystem이고 World는 Destroyed다(저장소 해제 전). 생성
// 실패(Initialize 실패) World도 통지되고, 엔진 종료의 World 파괴도 통지된다(e-D7·e3-D5).
TEST(Engine_WorldDestroyedNotifiesSubsystems) {
    probe.Reset();
    SystemAllocator allocator;
    {
        const EngineSubsystemType subsystems[] = {
            MakeSubsystemType<EngineSubsystem, TokenOfferer>("TokenOfferer")};
        RecordingClient client;
        EngineConfig config = OuterConfig(subsystems);
        config.client = &client;
        Engine engine(allocator);
        REQUIRE(engine.Initialize(config));

        WorldCreateDesc first;
        first.name = "First";
        auto world = engine.CreateWorld(first);
        REQUIRE(world);
        REQUIRE(engine.DestroyWorld(world.Value()));
        CHECK(probe.eventCount == 2);
        CHECK(EventIs(0, "client:First"));
        CHECK(EventIs(1, "subsystem:First"));

        const WorldSubsystemType failing[] = {
            MakeSubsystemType<WorldSubsystem, FailingInitWorldSubsystem>("FailingInit")};
        WorldCreateDesc doomed;
        doomed.name = "Doomed";
        doomed.subsystems = failing;
        CHECK(engine.CreateWorld(doomed).Error() == ErrorCode::DependencyFailed);
        CHECK(engine.WorldCount() == 0);
        CHECK(probe.eventCount == 4);
        CHECK(EventIs(2, "client:Doomed"));
        CHECK(EventIs(3, "subsystem:Doomed"));

        WorldCreateDesc last;
        last.name = "Last";
        REQUIRE(engine.CreateWorld(last));
        REQUIRE(engine.Shutdown());
        CHECK(probe.eventCount == 6);
        CHECK(EventIs(4, "client:Last"));
        CHECK(EventIs(5, "subsystem:Last"));
        CHECK(probe.destroyedStateSeen);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace engine_outer_object_tests_file
