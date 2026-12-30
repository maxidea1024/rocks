#include "ActorExtensionTestSupport.h"

#include <Core/Text/StringBuilder.h>
#include <Gameplay/GameInstance.generated.h>
#include <ModularGameplay/ActorExtensionReceiver.h>
#include <ModularGameplay/ActorExtensionTags.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <stdio.h>
#include <string.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

namespace rocks::test::actor_extension {

namespace {

constexpr double ExtensionFrameSeconds = 1.0 / 60.0;

template <class T>
Result<TypeRegistrationToken> RegisterExtensionType(TypeRegistry& types) noexcept {
    return RegisterNativeClass<T>(types);
}

LogSystemConfig ExtensionLogConfig() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    return config;
}

} // namespace

Result<void> RegisterExtensionTypes(TypeRegistry& types) noexcept {
    SystemAllocator allocator;
    Array<TypeRegistrationToken> tokens(allocator);
    return RegisterExtensionTypes(types, tokens);
}

Result<void> RegisterExtensionTypes(TypeRegistry& types,
                                    Array<TypeRegistrationToken>& tokens) noexcept {
    using Register = Result<TypeRegistrationToken> (*)(TypeRegistry&) noexcept;
    constexpr Register all[] = {
        &RegisterExtensionType<HeroActor>,   &RegisterExtensionType<SquireActor>,
        &RegisterExtensionType<CartActor>,   &RegisterExtensionType<RockActor>,
        &RegisterExtensionType<BasePart>,    &RegisterExtensionType<Part>,
        &RegisterExtensionType<SpecialPart>, &RegisterExtensionType<ExtraPart>,
        &RegisterExtensionType<ScenePart>,   &RegisterExtensionType<SinglePart>,
    };
    for (const Register registerType : all) {
        auto registered = registerType(types);
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }

        if (auto kept = tokens.TryPushBack(registered.Value()); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<void> HeroActor::OnAwake() noexcept {
    if (prepare != nullptr) {
        if (auto prepared = prepare(*this); !prepared) {
            return prepared;
        }
    }

    return AddExtensionReceiver(*this);
}

void HeroActor::OnDestroy(EndPlayReason) noexcept {
    if (!forgetsToRemove) {
        CHECK(RemoveExtensionReceiver(*this).IsOk());
    }
}

Result<void> CartActor::OnAwake() noexcept {
    return AddExtensionReceiver(*this);
}

void CartActor::OnDestroy(EndPlayReason) noexcept {
    CHECK(RemoveExtensionReceiver(*this).IsOk());
}

Result<void> ExtensionLogSink::Write(const LogEvent& event) noexcept {
    if (event.level == LogLevel::Error) {
        ++errors;
    } else if (event.level == LogLevel::Warning) {
        ++warnings;
    } else {
        return Result<void>::Success();
    }

    const usize bytes =
        event.message.ByteCount() < sizeof(last) - 1 ? event.message.ByteCount() : sizeof(last) - 1;
    memcpy(last, event.message.Data(), bytes);
    last[bytes] = 0;
    return Result<void>::Success();
}

ExtensionLogs::ExtensionLogs() noexcept
    : logs(allocator, ExtensionLogConfig()), started(logs.Start() && logs.AddSink(sink)),
      installed(logs) {
    if (!started) {
        platform::Fatal("Manual log system did not start");
    }

    // 앞 시험에서 버린 기록의 알림은 세지 않는다.
    (void)logs.Pump();
    sink.errors = 0;
    sink.warnings = 0;
}

bool ExtensionLogs::Took(uint32 errors, uint32 warnings) noexcept {
    (void)logs.Pump();
    const bool matched = sink.errors == errors && sink.warnings == warnings;
    if (!matched) {
        printf("  %u errors and %u warnings, last '%s'\n", sink.errors, sink.warnings, sink.last);
    }

    sink.errors = 0;
    sink.warnings = 0;
    return matched;
}

Result<void*> FailingAllocator::Allocate(usize bytes, usize alignment, uint32 tag) noexcept {
    if (remaining != 0 && --remaining == 0) {
        failed = true;
        return Result<void*>::Failure(ErrorCode::OutOfMemory);
    }

    return inner.Allocate(bytes, alignment, tag);
}

Result<void> FailingAllocator::Deallocate(void* address) noexcept {
    return inner.Deallocate(address);
}

void EventTrace::Add(char handler, tags::TagId event) noexcept {
    const char kind = event == ExtensionReceiverAdded.Id()     ? 'A'
                      : event == ExtensionReceiverRemoved.Id() ? 'R'
                      : event == ExtensionHandlerAdded.Id()    ? '+'
                      : event == ExtensionHandlerRemoved.Id()  ? '-'
                      : event == ExtensionActorReady.Id()      ? '!'
                                                               : '?';
    if (length + 2 < sizeof(text)) {
        text[length++] = handler;
        text[length++] = kind;
        text[length] = 0;
    }
}

bool EventTrace::Took(const char* expected) noexcept {
    const bool same = strcmp(text, expected) == 0;
    if (!same) {
        printf("  expected '%s', events '%s'\n", expected, text);
    }

    length = 0;
    text[0] = 0;
    return same;
}

ExtensionGame::ExtensionGame() noexcept {
    static const GameInstanceSubsystemType subsystems[] = {ActorExtensionSubsystem::Type()};
    game.subsystems = subsystems;
    game.timeStep = {ExtensionFrameSeconds, 0.25, 8};
    game.defaultMap.name = "Field";
    config.modules = &ProcessModules();
    config.fixedFrameDeltaSeconds = ExtensionFrameSeconds;
    config.registerTypes = &RegisterExtensionTypes;
}

ExtensionGame::~ExtensionGame() {
    End();
    HeroActor::prepare = nullptr;
    HeroActor::forgetsToRemove = false;
    Part::onAwake = nullptr;
}

void ExtensionGame::End() noexcept {
    if (engine) {
        CHECK(engine->Shutdown().IsOk());
    }

    engine.Reset();
    client.Reset();
}

Result<void> ExtensionGame::Start() noexcept {
    auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
    if (!madeClient) {
        return Result<void>::Failure(madeClient.Error());
    }

    client = Move(madeClient.Value());
    config.client = client.Get();
    auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
    if (!madeEngine) {
        return Result<void>::Failure(madeEngine.Error());
    }

    engine = Move(madeEngine.Value());
    if (auto started = engine->Initialize(config); !started) {
        return started;
    }

    return engine->RunFrame();
}

Result<void> ExtensionGame::OpenAnotherWorld(WorldKind kind) noexcept {
    MapDesc map;
    map.name = "Forest";
    map.kind = kind;
    return client->WithInstance(
        [&map](GameInstance& instance) noexcept { return instance.OpenWorld(map); });
}

World& ExtensionGame::Current() noexcept {
    auto world = client->WithInstance([](GameInstance& instance) noexcept {
        return reinterpret_cast<uptr>(instance.CurrentWorld());
    });
    return *reinterpret_cast<World*>(world.Value());
}

ObjectHandle ExtensionGame::SpawnType(TypeId type) noexcept {
    auto spawned = Current().SpawnActor(type);
    return spawned ? spawned.Value() : ObjectHandle{};
}

uint32 ExtensionGame::CountType(ObjectHandle actor, TypeId type) noexcept {
    return CountComponents(Current(), actor, type);
}

uint32 CountComponents(World& world, ObjectHandle actor, TypeId type) noexcept {
    constexpr uint32 MaxComponents = 16;
    ObjectHandle components[MaxComponents];
    auto count = world.GetComponents(actor, components);
    CHECK(count && count.Value() <= MaxComponents);
    if (!count) {
        return 0;
    }

    ObjectAccessScope scope(world.Access());
    uint32 found = 0;
    for (uint32 index = 0; index < count.Value() && index < MaxComponents; ++index) {
        auto lease = world.Objects().AcquireType(world.Access(), components[index]);
        if (!world.IsDestroyRequested(components[index]) && lease && lease.Value().IsA(type)) {
            ++found;
        }
    }

    return found;
}

bool ExtensionGame::Describes(const char* text) noexcept {
    StringBuilder<> described(allocator);
    CHECK(Extensions().Describe(described).IsOk());
    const StringView shown = described.View();
    const bool found = shown.Contains(text);
    if (!found) {
        printf("  missing '%s' in\n%.*s\n", text, static_cast<int>(shown.ByteCount()),
               shown.Data());
    }

    return found;
}

ExtensionHandlerHandle ExtensionGame::Listen(TypeId receiverClass, char name,
                                             EventTrace& trace) noexcept {
    return ListenWith(receiverClass,
                      [name, &trace](World&, ObjectHandle, tags::TagId event) noexcept {
                          trace.Add(name, event);
                      });
}

} // namespace rocks::test::actor_extension
