// World 디버그 글자 목록 시험이다(Docs/Design/EngineRuntime 45.6절): 기본값과 자리, 묶음의 차례,
// 수명, Actor 파괴, 상한, 오류 값, Subsystem이 없는 World.
#include "../Private/Debug/DebugTextSettings.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/Color.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Debug/DebugDraw.h>
#include <World/Debug/DebugText.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>

namespace rocks::test::debug_text_tests_file {

namespace {

// 2의 거듭제곱이라 빼도 오차가 없다.
constexpr double FrameSeconds = 1.0 / 64.0;
constexpr double MaxFrameSeconds = 0.25;
constexpr uint32 MaxFixedSteps = 8;
const Vec3d Somewhere(10.0, 20.0, 30.0);

class WorldWarningCount final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && event.category == StringView(LogWorld.Name())) {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

// 시험 동안 Manual LogSystem을 설치하고 World 범주의 Warning을 센다.
struct WorldLogs {
    WorldLogs() noexcept
        : logs(allocator, MakeConfig()), started(logs.Start() && logs.AddSink(counter)),
          installed(logs) {
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return counter.warnings;
    }

    SystemAllocator allocator;
    WorldWarningCount counter;
    LogSystem logs;
    bool started;
    // 시작한 뒤에 설치하고 먼저 뗀다(마지막에 선언).
    LogInstallScope installed;
};

enum class TextWorldKind : uint8 {
    Plain,
    // 설정 문맥이 있어 CVar를 바꿀 수 있다.
    Configured,
    // DebugTextSubsystem이 없다.
    WithoutTexts,
    // 편집 World다(Tick 없이 UpdateEditorFrame으로 흐른다).
    Editor
};

struct TextWorld {
    explicit TextWorld(TextWorldKind kind) noexcept
        : settings(rocks::test::config::DevelopmentRules()), types(allocator),
          modules(types, allocator) {
        rocks::config::ConfigContext& context = settings.Context();
        const bool registered =
            RegisterWorldTypes(modules).IsOk() && RegisterDebugTextSettings(context).IsOk();
        subsystemTypes[0] = DebugTextSubsystem::Type();
        WorldDesc desc;
        desc.name = "DebugText";
        desc.context = {0x54455854ull, 1};
        desc.kind = kind == TextWorldKind::Editor ? WorldKind::Editor : WorldKind::Game;
        desc.timeStep = {FrameSeconds, MaxFrameSeconds, MaxFixedSteps};
        desc.subsystems = Span<const WorldSubsystemType>(
            subsystemTypes, kind == TextWorldKind::WithoutTexts ? 0 : 1);
        desc.settings = kind == TextWorldKind::Configured ? &context : nullptr;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
            ready = registered && world->Initialize().IsOk() &&
                    (kind == TextWorldKind::Editor || world->BeginPlay().IsOk());
        }
    }

    ~TextWorld() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    DebugTextSubsystem& Texts() noexcept {
        return *world->GetSubsystem<DebugTextSubsystem>();
    }

    bool Tick() noexcept {
        return world->Tick(FrameSeconds).IsOk();
    }

    // 뿌리가 location에 있는 Actor다.
    ObjectHandle SpawnAt(const Vec3d& location) noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return {};
        }

        auto root = world->AddComponent<SceneComponent>(actor.Value());
        const bool placed =
            root &&
            world
                ->With<Actor>(actor.Value(),
                              [&](Actor& value) noexcept {
                                  return value.SetRootComponent(root.Value()).IsOk();
                              })
                .IsOk() &&
            MoveRoot(actor.Value(), location);
        return placed ? actor.Value() : ObjectHandle{};
    }

    bool MoveRoot(ObjectHandle actor, const Vec3d& location) noexcept {
        auto root = world->With<Actor>(
            actor, [](const Actor& value) noexcept { return value.RootComponent(); });
        return root && world
                           ->With<SceneComponent>(root.Value(),
                                                  [&](SceneComponent& value) noexcept {
                                                      return value.SetRelativeLocation(location);
                                                  })
                           .IsOk();
    }

    bool Run(StringView line) noexcept {
        rocks::config::ConfigContext& context = settings.Context();
        return context.ExecuteConsoleLine(line, nullptr) && context.Sync();
    }

    // 설정 문맥은 World보다 오래 산다(먼저 선언).
    rocks::test::config::ConfigFixture settings;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    WorldSubsystemType subsystemTypes[1];
    UniquePtr<World> world;
    bool ready = false;
};

DebugTextOptions Lasting(float seconds) noexcept {
    DebugTextOptions options;
    options.duration = seconds;
    return options;
}

DebugTextOptions On(ObjectHandle actor) noexcept {
    DebugTextOptions options;
    options.baseActor = actor;
    return options;
}

// 지금 글자를 차례대로 이은 것이 expected인가다(시험 글자는 한 글자씩이다).
bool Reads(const DebugTextSubsystem& texts, StringView expected) noexcept {
    if (texts.Texts().Size() != expected.ByteCount()) {
        return false;
    }

    for (usize index = 0; index < expected.ByteCount(); ++index) {
        const StringView text = texts.Texts()[index].text.View();
        if (text.ByteCount() != 1 || text.Data()[0] != expected.Data()[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// 옵션 없는 글자는 흰색이고 그림자가 없으며 지울 때까지 남는다.
TEST(DebugText_DefaultsAndOptions) {
    TextWorld fixture(TextWorldKind::Plain);
    REQUIRE(fixture.ready);
    DebugTextSubsystem& texts = fixture.Texts();
    CHECK(texts.Texts().IsEmpty());
    REQUIRE(texts.Add(Somewhere, "Hello", DebugTextOptions()));
    REQUIRE(texts.Texts().Size() == 1);
    const DebugTextEntry& plain = texts.Texts()[0];
    CHECK(plain.text.View() == "Hello" && plain.location == Somewhere);
    CHECK(plain.color == Color::White() && plain.fontScale == 1.0f && !plain.drawShadow);
    CHECK(plain.duration == DebugTextPersistent && plain.baseActor.IsNull());
    CHECK(!plain.shown && plain.frame == fixture.world->Clock().FrameIndex());

    DebugTextOptions options;
    options.color = Color(1, 2, 3, 4);
    options.duration = 2.0f;
    options.drawShadow = true;
    options.fontScale = 1.5f;
    REQUIRE(texts.Add(Somewhere, "Styled", options));
    const DebugTextEntry& styled = texts.Texts()[1];
    CHECK(styled.color == options.color && styled.fontScale == 1.5f && styled.drawShadow);
    CHECK(styled.duration == 2.0f);

    // 네 채널이 모두 0일 때만 흰색으로 바꾼다.
    options.color = Color(0, 0, 0, 0);
    REQUIRE(texts.Add(Somewhere, "Unset", options));
    CHECK(texts.Texts()[2].color == Color::White());
    options.color = Color(0, 0, 0);
    REQUIRE(texts.Add(Somewhere, "Black", options));
    CHECK(texts.Texts()[3].color == Color(0, 0, 0));

    for (usize index = 1; index < texts.Texts().Size(); ++index) {
        CHECK(texts.Texts()[index].id != texts.Texts()[index - 1].id);
    }
}

// Actor 기준 자리는 넣을 때 정하고, 뒤에 Actor가 움직여도 그대로다.
TEST(DebugText_ActorLocationIsFixedWhenAdded) {
    TextWorld fixture(TextWorldKind::Plain);
    REQUIRE(fixture.ready);
    const ObjectHandle actor = fixture.SpawnAt(Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    DebugTextSubsystem& texts = fixture.Texts();
    REQUIRE(texts.Add(Vec3d(0.0, 0.0, 50.0), "a", On(actor)));
    REQUIRE(fixture.MoveRoot(actor, Vec3d(500.0, 0.0, 0.0)) && fixture.Tick());
    REQUIRE(texts.Add(Vec3d(0.0, 0.0, 50.0), "b", On(actor)));
    REQUIRE(Reads(texts, "ab"));
    CHECK(texts.Texts()[0].location == Vec3d(100.0, 0.0, 50.0));
    CHECK(texts.Texts()[1].location == Vec3d(500.0, 0.0, 50.0));
}

// 같은 Actor의 글자는 이어지고, 빈 글자는 그 묶음만 지운다.
TEST(DebugText_GroupsStayTogether) {
    TextWorld fixture(TextWorldKind::Plain);
    REQUIRE(fixture.ready);
    const ObjectHandle first = fixture.SpawnAt(Vec3d());
    const ObjectHandle second = fixture.SpawnAt(Vec3d());
    REQUIRE(!first.IsNull() && !second.IsNull());
    DebugTextSubsystem& texts = fixture.Texts();
    const auto fill = [&]() noexcept {
        return texts.Add(Somewhere, "a", On(first)).IsOk() &&
               texts.Add(Somewhere, "w", DebugTextOptions()).IsOk() &&
               texts.Add(Somewhere, "x", On(second)).IsOk() &&
               texts.Add(Somewhere, "b", On(first)).IsOk() &&
               texts.Add(Somewhere, "v", DebugTextOptions()).IsOk() &&
               texts.Add(Somewhere, "y", On(second)).IsOk();
    };
    REQUIRE(fill());
    CHECK(Reads(texts, "abwvxy"));
    REQUIRE(texts.Add(Somewhere, "", DebugTextOptions()));
    CHECK(Reads(texts, "abxy"));
    REQUIRE(texts.Add(Somewhere, "", On(first)));
    CHECK(Reads(texts, "xy"));
    // 지울 것이 없어도 된다.
    REQUIRE(texts.Add(Somewhere, "", On(first)));
    CHECK(Reads(texts, "xy"));
    texts.Remove(second);
    CHECK(texts.Texts().IsEmpty());
    REQUIRE(fill());
    texts.Clear();
    CHECK(texts.Texts().IsEmpty());
}

// 시간은 처음 보인 프레임부터 잰다. 아무리 짧아도 한 번은 보인다.
TEST(DebugText_LifetimeStartsWhenShown) {
    TextWorld fixture(TextWorldKind::Plain);
    REQUIRE(fixture.ready);
    DebugTextSubsystem& texts = fixture.Texts();
    constexpr float Frame = static_cast<float>(FrameSeconds);
    REQUIRE(texts.Add(Somewhere, "0", Lasting(0.0f)));
    REQUIRE(texts.Add(Somewhere, "s", Lasting(Frame / 1024.0f)));
    REQUIRE(texts.Add(Somewhere, "n", Lasting(-2.0f)));
    REQUIRE(texts.Add(Somewhere, "1", Lasting(Frame)));
    REQUIRE(texts.Add(Somewhere, "3", Lasting(Frame * 3.0f)));
    REQUIRE(texts.Add(Somewhere, "p", Lasting(DebugTextPersistent)));
    // Tick 밖에서 넣은 글자도 보이기 전에는 빠지지 않는다.
    REQUIRE(fixture.Tick());
    CHECK(Reads(texts, "0sn13p"));
    // 보인 프레임의 시간이 든다. 같은 프레임에 두 번 알려도 한 번만 센다.
    texts.NoteShown();
    CHECK(Reads(texts, "3p"));
    texts.NoteShown();
    CHECK(Reads(texts, "3p"));
    REQUIRE(fixture.Tick());
    CHECK(Reads(texts, "3p"));
    REQUIRE(fixture.Tick());
    CHECK(Reads(texts, "p"));

    // 앞 글자를 보인 뒤에 넣은 글자는 아직 보이지 않았다.
    REQUIRE(texts.Add(Somewhere, "1", Lasting(0.0f)));
    REQUIRE(fixture.Tick());
    CHECK(Reads(texts, "p1"));
    texts.NoteShown();
    CHECK(Reads(texts, "p"));
    for (uint32 frame = 0; frame < 100; ++frame) {
        REQUIRE(fixture.Tick());
        texts.NoteShown();
    }

    CHECK(Reads(texts, "p"));
}

// 그리는 쪽이 없는 World에서도 쌓이지 않는다.
TEST(DebugText_UnshownTextsExpire) {
    TextWorld fixture(TextWorldKind::Plain);
    REQUIRE(fixture.ready && fixture.Tick());
    DebugTextSubsystem& texts = fixture.Texts();
    REQUIRE(texts.Add(Somewhere, "0", Lasting(0.0f)));
    REQUIRE(texts.Add(Somewhere, "4", Lasting(static_cast<float>(FrameSeconds) * 4.0f)));
    REQUIRE(fixture.Tick());
    CHECK(Reads(texts, "04"));
    REQUIRE(fixture.Tick());
    CHECK(Reads(texts, "4"));
    REQUIRE(fixture.Tick());
    CHECK(Reads(texts, "4"));
    REQUIRE(fixture.Tick());
    CHECK(texts.Texts().IsEmpty());
}

// World가 멈추면 시간이 흐르지 않는다. 한 번만 보일 글자는 멈춰 있어도 빠진다.
TEST(DebugText_PauseKeepsRemainingTime) {
    TextWorld fixture(TextWorldKind::Plain);
    REQUIRE(fixture.ready && fixture.Tick());
    DebugTextSubsystem& texts = fixture.Texts();
    fixture.world->SetPaused(true);
    REQUIRE(fixture.Tick());
    REQUIRE(texts.Add(Somewhere, "2", Lasting(static_cast<float>(FrameSeconds) * 2.0f)));
    REQUIRE(texts.Add(Somewhere, "0", Lasting(0.0f)));
    for (uint32 frame = 0; frame < 10; ++frame) {
        texts.NoteShown();
        CHECK(Reads(texts, "2"));
        REQUIRE(fixture.Tick());
    }

    // 디버그 단일 스텝은 그 한 프레임만큼 흐른다.
    REQUIRE(fixture.world->Clock().RequestSingleStep());
    REQUIRE(fixture.Tick() && fixture.Tick() && fixture.Tick());
    CHECK(Reads(texts, "2"));
    fixture.world->SetPaused(false);
    REQUIRE(fixture.Tick() && fixture.Tick());
    CHECK(texts.Texts().IsEmpty());
}

// 매 프레임 상한까지 다시 넣어도 앞 프레임의 글자와 겹쳐 세지 않는다.
TEST(DebugText_RedrawnTextsFitTheLimitEveryFrame) {
    WorldLogs logs;
    REQUIRE(logs.started);
    TextWorld fixture(TextWorldKind::Plain);
    REQUIRE(fixture.ready);
    DebugTextSubsystem& texts = fixture.Texts();
    const uint32 before = logs.Warnings();
    for (uint32 frame = 0; frame < 4; ++frame) {
        for (int32 index = 0; index < DebugTextDefaultMaxPerActor; ++index) {
            REQUIRE(texts.Add(Somewhere, "a", Lasting(0.0f)));
        }

        REQUIRE(fixture.Tick());
        CHECK(texts.Texts().Size() == static_cast<usize>(DebugTextDefaultMaxPerActor));
        texts.NoteShown();
    }

    CHECK(logs.Warnings() == before);
}

// 그 프레임의 시간만큼 보이게 다시 넣는 글자는 프레임 길이가 바뀌어도 겹치지 않는다.
TEST(DebugText_FrameLongTextsNeverOverlap) {
    TextWorld fixture(TextWorldKind::Plain);
    REQUIRE(fixture.ready);
    DebugTextSubsystem& texts = fixture.Texts();
    constexpr double Lengths[] = {1.0 / 60.0, 1.0 / 90.0, 1.0 / 75.0, 1.0 / 144.0, 1.0 / 60.0};
    for (uint32 round = 0; round < 200; ++round) {
        for (const double seconds : Lengths) {
            // Actor Tick처럼 이 프레임의 시간으로 넣는다.
            REQUIRE(texts.Add(Somewhere, "a", Lasting(static_cast<float>(seconds))));
            REQUIRE(fixture.world->Tick(seconds));
            REQUIRE(Reads(texts, "a"));
            texts.NoteShown();
            REQUIRE(texts.Texts().IsEmpty());
        }
    }
}

// 편집 World에서도 보인 글자는 시간이 되면 빠지고, 보이지 않는 글자도 쌓이지 않는다.
TEST(DebugText_ExpiresInEditorWorlds) {
    TextWorld fixture(TextWorldKind::Editor);
    REQUIRE(fixture.ready);
    DebugTextSubsystem& texts = fixture.Texts();
    REQUIRE(texts.Add(Somewhere, "0", Lasting(0.0f)));
    REQUIRE(texts.Add(Somewhere, "3", Lasting(static_cast<float>(FrameSeconds) * 3.0f)));
    REQUIRE(fixture.world->UpdateEditorFrame(FrameSeconds));
    texts.NoteShown();
    CHECK(Reads(texts, "3"));
    REQUIRE(fixture.world->UpdateEditorFrame(FrameSeconds));
    texts.NoteShown();
    CHECK(Reads(texts, "3"));
    REQUIRE(fixture.world->UpdateEditorFrame(FrameSeconds));
    texts.NoteShown();
    CHECK(texts.Texts().IsEmpty());

    constexpr int32 HalfLimit = DebugTextDefaultMaxPerActor / 2;
    for (uint32 frame = 0; frame < 8; ++frame) {
        for (int32 index = 0; index < HalfLimit; ++index) {
            REQUIRE(texts.Add(Somewhere, "a", Lasting(0.0f)));
        }

        REQUIRE(fixture.world->UpdateEditorFrame(FrameSeconds));
        CHECK(texts.Texts().Size() <= static_cast<usize>(HalfLimit) * 2);
    }

    REQUIRE(fixture.world->UpdateEditorFrame(FrameSeconds));
    REQUIRE(fixture.world->UpdateEditorFrame(FrameSeconds));
    CHECK(texts.Texts().IsEmpty());
}

// Actor가 사라지면 그 묶음만 빠지고, 파괴 대기 Actor에는 넣을 수 없다.
TEST(DebugText_LeavesWithItsActor) {
    TextWorld fixture(TextWorldKind::Plain);
    REQUIRE(fixture.ready);
    const ObjectHandle gone = fixture.SpawnAt(Vec3d());
    const ObjectHandle stays = fixture.SpawnAt(Vec3d());
    REQUIRE(!gone.IsNull() && !stays.IsNull() && fixture.Tick());
    DebugTextSubsystem& texts = fixture.Texts();
    REQUIRE(texts.Add(Somewhere, "g", On(gone)) && texts.Add(Somewhere, "s", On(stays)) &&
            texts.Add(Somewhere, "w", DebugTextOptions()));
    REQUIRE(fixture.world->DestroyActor(gone));
    CHECK(texts.Add(Somewhere, "h", On(gone)).Error() == ErrorCode::InvalidArgument);
    REQUIRE(fixture.Tick());
    CHECK(Reads(texts, "sw"));
    REQUIRE(fixture.Tick());
    CHECK(texts.Add(Somewhere, "h", On(gone)).Error() == ErrorCode::InvalidArgument);
}

// 묶음마다의 상한은 CVar로 바꾸고, 넘친 글자는 버리고 한 번만 알린다.
TEST(DebugText_LimitPerActor) {
    WorldLogs logs;
    REQUIRE(logs.started);
    TextWorld fixture(TextWorldKind::Configured);
    REQUIRE(fixture.ready);
    const ObjectHandle actor = fixture.SpawnAt(Vec3d());
    REQUIRE(!actor.IsNull());
    DebugTextSubsystem& texts = fixture.Texts();
    for (int32 index = 0; index < DebugTextDefaultMaxPerActor; ++index) {
        REQUIRE(texts.Add(Somewhere, "a", On(actor)));
    }

    const uint32 before = logs.Warnings();
    CHECK(texts.Add(Somewhere, "a", On(actor)).Error() == ErrorCode::CapacityExceeded);
    CHECK(texts.Add(Somewhere, "a", On(actor)).Error() == ErrorCode::CapacityExceeded);
    CHECK(logs.Warnings() == before + 1);
    CHECK(texts.Texts().Size() == static_cast<usize>(DebugTextDefaultMaxPerActor));
    // 다른 묶음은 따로 센다.
    REQUIRE(texts.Add(Somewhere, "w", DebugTextOptions()));
    texts.Clear();

    REQUIRE(fixture.Run("world.debug_text.max_per_actor 2"));
    REQUIRE(texts.Add(Somewhere, "a", On(actor)) && texts.Add(Somewhere, "b", On(actor)));
    CHECK(texts.Add(Somewhere, "c", On(actor)).Error() == ErrorCode::CapacityExceeded);
    CHECK(Reads(texts, "ab"));

    for (const StringView unlimited : {StringView("world.debug_text.max_per_actor 0"),
                                       StringView("world.debug_text.max_per_actor -1")}) {
        texts.Clear();
        REQUIRE(fixture.Run(unlimited));
        for (int32 index = 0; index <= DebugTextDefaultMaxPerActor; ++index) {
            REQUIRE(texts.Add(Somewhere, "a", On(actor)));
        }
    }
}

// World 전체 상한은 묶음 상한이 없어도 지킨다.
TEST(DebugText_LimitPerWorld) {
    WorldLogs logs;
    REQUIRE(logs.started);
    TextWorld fixture(TextWorldKind::Configured);
    REQUIRE(fixture.ready && fixture.Run("world.debug_text.max_per_actor 0"));
    DebugTextSubsystem& texts = fixture.Texts();
    for (usize index = 0; index < DebugTextMaxEntries; ++index) {
        REQUIRE(texts.Add(Somewhere, "a", DebugTextOptions()));
    }

    const uint32 before = logs.Warnings();
    CHECK(texts.Add(Somewhere, "b", DebugTextOptions()).Error() == ErrorCode::CapacityExceeded);
    CHECK(texts.Add(Somewhere, "b", DebugTextOptions()).Error() == ErrorCode::CapacityExceeded);
    CHECK(logs.Warnings() == before + 1 && texts.Texts().Size() == DebugTextMaxEntries);
    texts.Clear();
    CHECK(texts.Add(Somewhere, "b", DebugTextOptions()));
}

// 잘못된 값은 목록을 바꾸지 않는다.
TEST(DebugText_RejectsInvalidValues) {
    TextWorld fixture(TextWorldKind::Plain);
    TextWorld other(TextWorldKind::Plain);
    REQUIRE(fixture.ready && other.ready);
    DebugTextSubsystem& texts = fixture.Texts();
    REQUIRE(texts.Add(Somewhere, "k", DebugTextOptions()));
    constexpr double Infinity = platform::PlatformMath::Infinity<double>();
    constexpr float InfiniteFloat = platform::PlatformMath::Infinity<float>();
    for (const Vec3d& location : {Vec3d(Infinity, 0.0, 0.0), Vec3d(0.0, -Infinity, 0.0),
                                  Vec3d(0.0, 0.0, Infinity - Infinity)}) {
        CHECK(texts.Add(location, "x", DebugTextOptions()).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(texts.Add(Somewhere, "x", Lasting(InfiniteFloat)).Error() == ErrorCode::InvalidArgument);
    for (const float scale : {0.0f, -1.0f, InfiniteFloat}) {
        DebugTextOptions options;
        options.fontScale = scale;
        CHECK(texts.Add(Somewhere, "x", options).Error() == ErrorCode::InvalidArgument);
    }

    const ObjectHandle foreign = other.SpawnAt(Vec3d());
    REQUIRE(!foreign.IsNull());
    CHECK(texts.Add(Somewhere, "x", On(foreign)).Error() == ErrorCode::InvalidArgument);
    CHECK(Reads(texts, "k"));

    SystemAllocator allocator;
    DebugTextSubsystem detached(allocator);
    CHECK(detached.Add(Somewhere, "x", DebugTextOptions()).Error() == ErrorCode::NotReady);
}

// 게임 코드의 함수는 목록에 넣고, 디버그 그리기가 없는 빌드나 목록이 없는 World에서는 아무것도 하지
// 않는다.
TEST(DebugDraw_StringsReachTheList) {
    TextWorld fixture(TextWorldKind::Plain);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    DebugTextSubsystem& texts = fixture.Texts();
    DrawDebugString(world, Somewhere, "a");
    DrawDebugString(world, Somewhere, "b", Lasting(1.0f));
    DrawDebugString(world, Vec3d(platform::PlatformMath::Infinity<double>(), 0.0, 0.0), "c");
#if ROCKS_DEBUG_DRAWING
    CHECK(Reads(texts, "ab") && texts.Texts()[1].duration == 1.0f);
    DrawDebugString(world, Somewhere, "");
    CHECK(texts.Texts().IsEmpty());
    DrawDebugString(world, Somewhere, "a");
    FlushDebugStrings(world);
#endif
    CHECK(texts.Texts().IsEmpty());

    TextWorld bare(TextWorldKind::WithoutTexts);
    REQUIRE(bare.ready && bare.world->GetSubsystem<DebugTextSubsystem>() == nullptr);
    DrawDebugString(*bare.world, Somewhere, "a");
    FlushDebugStrings(*bare.world);
}

} // namespace rocks::test::debug_text_tests_file
