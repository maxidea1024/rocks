#include "../../GameFeatures/Tests/GameFeatureLogCapture.h"
#include "DebuggerGameTestSupport.h"

#include <Base/Compiler.h>
#include <Gameplay/Components/SpectatorPawnMovement.generated.h>
#include <Gameplay/Components/SpectatorPawnMovement.h>
#include <World/ActorRegeneration.h>
#include <World/Debug/LineBatcher.h>

// 게임에서 도는 디버거의 시험이다(Docs/Design/GameplayDebugger 3.8절). 출시 빌드에는 디버거가 없다.
#if ROCKS_DEBUG_DRAWING
namespace rocks::test::gameplay_debugger_subsystem_tests_file {

namespace {

using gameplay_debugger_test::DebuggerGame;
using gameplay_debugger_test::DebuggerTestPawn;
using gameplay_debugger_test::FrameSeconds;
using input::Key;

constexpr uint32 IntervalMilliseconds = 100;

// 시험 항목이 불린 기록이다. 시험마다 비운다.
struct ProbeRecord {
    uint32 made = 0;
    uint32 collected = 0;
    uint32 targetChanges = 0;
    uint32 keyPresses = 0;
    usize lastKey = 0;
    ObjectHandle target;
    ObjectHandle player;
    ObjectHandle playerPawn;
    Vec3d viewLocation;
    Vec3d viewDirection;
    // 항목 안에서 디버거를 고쳐 본 결과다.
    ErrorCode changeError = ErrorCode::None;
    // 있으면 대상 바뀜 알림 안에서도 고쳐 본다.
    GameplayDebuggerSubsystem* debugger = nullptr;
    ErrorCode notifiedError = ErrorCode::None;
};

ProbeRecord probe;

class ProbeCategory final : public GameplayDebuggerCategory {
public:
    ProbeCategory() noexcept {
        ++probe.made;
    }

    void Collect(const GameplayDebuggerContext& context,
                 GameplayDebuggerReport& out) noexcept override {
        ++probe.collected;
        probe.target = context.target;
        probe.player = context.player;
        probe.playerPawn = context.playerPawn;
        probe.viewLocation = context.viewLocation;
        probe.viewDirection = context.viewDirection;
        probe.changeError =
            context.world.GetSubsystem<GameplayDebuggerSubsystem>()->SetTarget(0, {}).Error();
        out.Line().Text("probe ").Value(static_cast<uint64>(probe.collected));
        out.AddPoint(context.viewLocation, 10.0f, Color::Green());
    }

    void OnKey(const GameplayDebuggerContext&, usize key) noexcept override {
        ++probe.keyPresses;
        probe.lastKey = key;
    }

    void OnTargetChanged() noexcept override {
        ++probe.targetChanges;
        if (probe.debugger != nullptr) {
            probe.notifiedError = probe.debugger->SetActive(0, false).Error();
        }
    }
};

class SlowCategory final : public GameplayDebuggerCategory {
public:
    void Collect(const GameplayDebuggerContext&, GameplayDebuggerReport& out) noexcept override {
        ++count;
        out.Line().Text("slow ").Value(count);
    }

    uint32 count = 0;
};

// 상한을 넘기는 항목이다.
class HugeCategory final : public GameplayDebuggerCategory {
public:
    void Collect(const GameplayDebuggerContext&, GameplayDebuggerReport& out) noexcept override {
        for (usize index = 0; index <= GameplayDebuggerMaxShapes; ++index) {
            out.AddPoint(Vec3d(), 1.0f, Color::Red());
        }
    }
};

constexpr GameplayDebuggerKey ProbeKeys[] = {{.key = Key::R, .help = "Do it"},
                                             {.key = Key::R, .shift = true, .help = "Undo it"}};

struct ProbeGame : DebuggerGame {
    ProbeGame() noexcept {
        probe = {};
        types[0] = MakeGameplayDebuggerCategoryType<ProbeCategory>("Probe");
        types[0].slot = 3;
        types[0].needsTarget = false;
        types[0].keys = ProbeKeys;
        types[1] = MakeGameplayDebuggerCategoryType<SlowCategory>("Slow");
        types[1].enabledByDefault = false;
        types[1].needsTarget = false;
        types[1].intervalMilliseconds = IntervalMilliseconds;
        types[2] = MakeGameplayDebuggerCategoryType<HugeCategory>("Huge");
        types[2].slot = 3;
        types[2].enabledByDefault = false;
        types[2].needsTarget = false;
        types[3] = MakeGameplayDebuggerCategoryType<SlowCategory>("Targeted");
        types[3].slot = 21;
        Add(Span<const GameplayDebuggerCategoryType>(types));
    }

    void Open() noexcept {
        if (!Debugger().SetActive(0, true)) {
            platform::Fatal("Test debugger could not be opened");
        }

        Frames(1);
    }

    GameplayDebuggerCategoryType types[4];
};

// 디버거가 그린 선이 있는지다.
bool DrawsShapes(DebuggerGame& scene) noexcept {
    auto* const lines = scene.World().GetSubsystem<LineBatchSubsystem>();
    DebugDrawView view;
    view.location = scene.viewLocation;
    lines->DrawSources(&view);
    return !lines->SourceBatcher().Lines().IsEmpty();
}

struct HandlePair {
    ObjectHandle from;
    ObjectHandle to;
};

ObjectHandle RemapPair(void* user, ObjectHandle old) noexcept {
    const HandlePair& pair = *static_cast<const HandlePair*>(user);
    return pair.from == old ? pair.to : old;
}

// 에디터가 클래스를 다시 만들 때처럼 actor를 새 객체로 바꾼다. 실패하면 null이다.
ObjectHandle Regenerate(DebuggerGame& scene, ObjectHandle actor) noexcept {
    World& world = scene.World();
    ActorRegenerationRecord record(scene.allocator);
    if (!world.CaptureActorRegeneration(actor, record) ||
        !world.EndActorsForRegeneration(Span<const ObjectHandle>(&actor, 1))) {
        return {};
    }

    const auto fresh = world.SpawnActorForRegeneration(record.type, record);
    if (!fresh) {
        return {};
    }

    HandlePair pair{actor, fresh.Value()};
    const bool isDone =
        world.RestoreActorRegeneration(fresh.Value(), record, &RemapPair, &pair).IsOk() &&
        world.RemapRegeneratedHandles(&RemapPair, &pair).IsOk() &&
        world.FinishSpawning(fresh.Value()).IsOk();
    return isDone ? fresh.Value() : ObjectHandle();
}

} // namespace

// 켜지 않으면 항목을 만들지도 부르지도 않는다.
TEST(GameplayDebuggerSubsystem_StaysIdleUntilOpened) {
    ProbeGame scene;
    scene.Start();
    scene.Frames(3);
    CHECK(probe.made == 0 && probe.collected == 0);
    CHECK(!scene.Debugger().IsActive(0));
    CHECK(scene.Screen().IsEmpty() && !DrawsShapes(scene));
    CHECK(scene.Debugger().FindReport(0, "Probe") == nullptr);
}

// 키로 켜면 보고 있는 Pawn을 고르고 매 프레임 모은다. 끄면 멈추고, 다시 켜면
// 대상을 새로 고른다.
TEST(GameplayDebuggerSubsystem_OpensWithTheKey) {
    ProbeGame scene;
    scene.Start();
    const ObjectHandle pawn = scene.SpawnInView(500.0);
    scene.Tap(Key::Apostrophe);
    REQUIRE(scene.Debugger().IsActive(0));
    CHECK(scene.Debugger().Target(0) == pawn);
    CHECK(probe.made == 1 && probe.collected == 1);
    CHECK(probe.target == pawn && probe.player == scene.ControllerHandle());
    CHECK((probe.viewLocation - scene.viewLocation).Length() < 1.0);
    CHECK(probe.viewDirection.x > 0.999);
    CHECK(probe.changeError == ErrorCode::WrongContext);
    scene.Frames(2);
    CHECK(probe.collected == 3);
    CHECK(DrawsShapes(scene));
    CHECK(scene.Shows("[CATEGORY: Probe]\nprobe 3\n"));

    scene.Tap(Key::Apostrophe);
    CHECK(!scene.Debugger().IsActive(0));
    const uint32 collected = probe.collected;
    scene.Frames(2);
    CHECK(probe.collected == collected);
    CHECK(scene.Screen().IsEmpty() && !DrawsShapes(scene));

    const ObjectHandle closer = scene.SpawnInView(300.0);
    scene.Tap(Key::Apostrophe);
    CHECK(scene.Debugger().Target(0) == closer);
    CHECK(probe.made == 1);
}

// 보고 있는 Pawn이 없거나 Shift를 누르고 있으면 자기 Pawn으로 켠다.
TEST(GameplayDebuggerSubsystem_OpensOnTheOwnPawn) {
    ProbeGame scene;
    scene.Start();
    scene.Tap(Key::Apostrophe);
    CHECK(scene.Debugger().Target(0) == scene.own);
    scene.Tap(Key::Apostrophe);
    CHECK(!scene.Debugger().IsActive(0));

    const ObjectHandle pawn = scene.SpawnInView(500.0);
    scene.Press(Key::LeftShift);
    scene.Tap(Key::Apostrophe);
    CHECK(scene.Debugger().IsActive(0) && scene.Debugger().Target(0) == scene.own);
    scene.Tap(Key::Apostrophe);
    CHECK(!scene.Debugger().IsActive(0));
    scene.Release(Key::LeftShift);
    REQUIRE(scene.Debugger().SetActive(0, true));
    CHECK(scene.Debugger().Target(0) == pawn);
    // 이미 켜져 있으면 대상을 바꾸지 않는다.
    REQUIRE(scene.Debugger().SetTarget(0, scene.own));
    REQUIRE(scene.Debugger().SetActive(0, true));
    CHECK(scene.Debugger().Target(0) == scene.own);
}

// 조종하는 Pawn은 매번 다시 읽는다.
TEST(GameplayDebuggerSubsystem_TellsThePlayersPawn) {
    ProbeGame scene;
    scene.Start();
    scene.Open();
    CHECK(probe.player == scene.ControllerHandle() && probe.playerPawn == scene.own);
    REQUIRE(scene.Controller([](PlayerController& value) noexcept {
        value.UnPossess();
        return value.PawnHandle().IsNull();
    }));
    scene.Frames(1);
    CHECK(probe.playerPawn.IsNull());
}

// 시간 배율이 낮아도 누른 시간과 간격은 실제 시간이다.
TEST(GameplayDebuggerSubsystem_KeepsRealTimeWhileSlowed) {
    ProbeGame scene;
    scene.Start();
    REQUIRE(scene.Debugger().SetCategoryEnabled(0, "Slow", true));
    REQUIRE(scene.World().SetTimeDilation(0.1));
    scene.Press(Key::Apostrophe);
    scene.Frames(13);
    REQUIRE(scene.Debugger().IsActive(0));
    CHECK(scene.Shows("[CATEGORY: Slow]\nslow 1\n"));
    scene.Frames(7);
    CHECK(scene.Shows("[CATEGORY: Slow]\nslow 2\n"));
    scene.Release(Key::Apostrophe);
    CHECK(scene.Debugger().IsActive(0));
}

// PlayerController가 새 객체로 바뀌어도 키를 계속 받고 게임에 숨긴다.
TEST(GameplayDebuggerSubsystem_FollowsARegeneratedController) {
    ProbeGame scene;
    scene.Start();
    const ObjectHandle old = scene.ControllerHandle();
    const ObjectHandle fresh = Regenerate(scene, old);
    REQUIRE(!fresh.IsNull() && scene.ControllerHandle() == fresh);
    scene.Frames(1);
    scene.Press(Key::Apostrophe);
    CHECK(scene.Controller([](PlayerController& value) noexcept {
        return !value.PlayerInput().WasPressed(Key::Apostrophe);
    }));
    scene.Release(Key::Apostrophe);
    CHECK(scene.Debugger().IsActive(0));
    CHECK(probe.player == fresh);
}

// 이미 쓰는 키를 적은 항목은 Warning을 남긴다. 먼저 받은 쪽이 그대로 받는다.
TEST(GameplayDebuggerSubsystem_WarnsAboutKeysInUse) {
    game_feature_test::GameFeatureLogs logs("GameplayDebugger");
    constexpr GameplayDebuggerKey Taken[] = {{.key = Key::R, .help = "Same as Probe"},
                                             {.key = Key::Numpad4, .alt = true, .help = "Digit"},
                                             {.key = Key::T, .help = "Free"}};
    ProbeGame scene;
    scene.types[1].keys = Taken;
    scene.types[1].slot = 5;
    scene.Start();
    CHECK(logs.IsQuiet());
    scene.Open();
    logs.Pump();
    CHECK(logs.text.Count("Warning: ") == 2);
    CHECK(logs.text.Count("Key 0 of the gameplay debugger category Slow is already in use") == 1);
    CHECK(logs.text.Count("Key 1 of the gameplay debugger category Slow is already in use") == 1);
    scene.Tap(Key::R);
    CHECK(probe.keyPresses == 1);
}

// 항목은 Tick 밖에서 불릴 때도 디버거를 고칠 수 없다.
TEST(GameplayDebuggerSubsystem_RefusesChangesFromNotifications) {
    ProbeGame scene;
    scene.Start();
    scene.Open();
    probe.debugger = &scene.Debugger();
    REQUIRE(scene.Debugger().SetTarget(0, {}));
    CHECK(probe.notifiedError == ErrorCode::WrongContext);
    probe.debugger = nullptr;
    CHECK(scene.Debugger().IsActive(0));
    CHECK(scene.Debugger().SetActive(0, false));
}

// 누르고 있으면 켜지고 보는 Pawn을 계속 고른다. 후보가 없으면 앞의 대상이 남는다.
TEST(GameplayDebuggerSubsystem_HoldFollowsTheView) {
    ProbeGame scene;
    scene.Start();
    scene.Press(Key::Apostrophe);
    scene.Frames(13);
    REQUIRE(scene.Debugger().IsActive(0));
    CHECK(scene.Debugger().Target(0).IsNull());
    const ObjectHandle side = scene.SpawnInView(500.0, 200.0);
    scene.Frames(1);
    CHECK(scene.Debugger().Target(0) == side);
    const ObjectHandle middle = scene.SpawnInView(2000.0);
    scene.Frames(1);
    CHECK(scene.Debugger().Target(0) == middle);
    REQUIRE(scene.World().DestroyActor(middle));
    REQUIRE(scene.World().DestroyActor(side));
    scene.Frames(1);
    CHECK(scene.Debugger().Target(0).IsNull());

    scene.Press(Key::LeftShift);
    CHECK(scene.Debugger().Target(0) == scene.own);
    scene.Release(Key::Apostrophe);
    CHECK(scene.Debugger().IsActive(0) && scene.Debugger().Target(0) == scene.own);
}

// 고를 수 없는 Pawn과 거리, 각도의 경계다.
TEST(GameplayDebuggerSubsystem_SkipsPawnsThatDoNotCount) {
    ProbeGame scene;
    scene.Start();
    const auto selected = [&]() noexcept {
        const auto found = scene.Debugger().SelectViewedPawn(0);
        return found ? found.Value() : ObjectHandle();
    };
    CHECK(selected().IsNull());
    (void)scene.SpawnInView(25100.0);
    (void)scene.SpawnInView(100.0, 101.0);
    (void)scene.SpawnInView(-100.0);
    CHECK(selected().IsNull());

    const ObjectHandle hidden = scene.SpawnInView(100.0);
    REQUIRE(scene.World().With<Pawn>(
        hidden, [](Pawn& pawn) noexcept { (void)pawn.SetActorHiddenInGame(true); }));
    const ObjectHandle ghost = scene.SpawnInView(100.0);
    REQUIRE(scene.World().With<Pawn>(
        ghost, [](Pawn& pawn) noexcept { (void)pawn.SetActorEnableCollision(false); }));
    const ObjectHandle spectator = scene.SpawnInView(100.0);
    REQUIRE(scene.World().AddComponent<SpectatorPawnMovement>(spectator));
    CHECK(selected().IsNull());

    const ObjectHandle wide = scene.SpawnInView(100.0, 99.0);
    CHECK(selected() == wide);
    // 각도가 같으면 가까운 것이다. 만든 차례와 관계없다.
    const ObjectHandle distant = scene.SpawnInView(24900.0);
    CHECK(selected() == distant);
    const ObjectHandle close = scene.SpawnInView(300.0);
    CHECK(selected() == close);
    (void)scene.SpawnInView(600.0);
    CHECK(selected() == close);
}

// 대상이 사라지면 이름을 남기고 비운다. 대상이 필요한 항목은 멈춘다.
TEST(GameplayDebuggerSubsystem_RemembersTheNameOfADestroyedTarget) {
    ProbeGame scene;
    scene.Start();
    const ObjectHandle pawn = scene.SpawnInView(500.0);
    scene.Open();
    StringBuilder<> name(scene.allocator);
    name.AppendFormat("Debug actor: DebuggerTestPawn#{}   Time: ", pawn.slot);
    CHECK(scene.Shows(name.View()));
    CHECK(scene.Shows("[CATEGORY: Targeted]\nslow 1\n"));
    const uint32 changes = probe.targetChanges;

    REQUIRE(scene.World().DestroyActor(pawn));
    scene.Frames(1);
    CHECK(scene.Debugger().Target(0).IsNull());
    CHECK(probe.targetChanges == changes + 1);
    name.Clear();
    name.AppendFormat("Debug actor: DebuggerTestPawn#{} (destroyed)   Time: ", pawn.slot);
    CHECK(scene.Shows(name.View()));
    CHECK(!scene.Screen().Contains("Targeted]"));
    const GameplayDebuggerReport* const report = scene.Debugger().FindReport(0, "Targeted");
    REQUIRE(report != nullptr);
    CHECK(report->IsEmpty());

    CHECK(scene.Debugger().SetTarget(0, pawn).Error() == ErrorCode::InvalidArgument);
    // 이미 비어 있어도 남은 이름을 지운다.
    REQUIRE(scene.Debugger().SetTarget(0, {}));
    CHECK(scene.Shows("Debug actor: none   Time: "));
}

// 간격이 있는 항목은 실제 시간으로 잰다. 대상을 바꾸면 바로 다시 모은다.
TEST(GameplayDebuggerSubsystem_CollectsOnAnInterval) {
    ProbeGame scene;
    scene.Start();
    REQUIRE(scene.Debugger().SetCategoryEnabled(0, "slow", true));
    scene.Open();
    CHECK(scene.Shows("[CATEGORY: Slow]\nslow 1\n"));
    // 60프레임이면 1초이고 100ms 간격으로 열 번쯤이다.
    scene.Frames(4);
    CHECK(scene.Shows("[CATEGORY: Slow]\nslow 1\n"));
    scene.Frames(3);
    CHECK(scene.Shows("[CATEGORY: Slow]\nslow 2\n"));
    REQUIRE(scene.Debugger().SetTarget(0, scene.own));
    scene.Frames(1);
    CHECK(scene.Shows("[CATEGORY: Slow]\nslow 3\n"));

    // 멈춘 World에서도 모으고, 대상도 바꿀 수 있다.
    scene.World().SetPaused(true);
    const uint32 collected = probe.collected;
    scene.Frames(7);
    CHECK(probe.collected == collected + 7);
    CHECK(scene.Shows("[CATEGORY: Slow]\nslow 4\n"));
    const ObjectHandle pawn = scene.SpawnInView(500.0);
    REQUIRE(scene.Debugger().SelectViewedPawn(0));
    CHECK(scene.Debugger().Target(0) == pawn);
}

// 멈춘 World에서도 키가 듣고, 누른 시간은 실제 시간이다.
TEST(GameplayDebuggerSubsystem_KeysWorkWhilePaused) {
    ProbeGame scene;
    scene.Start();
    scene.World().SetPaused(true);
    scene.Tap(Key::Apostrophe);
    CHECK(scene.Debugger().IsActive(0));
    scene.Press(Key::Apostrophe);
    scene.Frames(15);
    scene.Release(Key::Apostrophe);
    // 길게 누른 것은 끄기가 아니다.
    CHECK(scene.Debugger().IsActive(0));
}

// 숫자 키는 지금 줄의 자리를 켜고 끈다. 자리가 겹친 항목은 빈 자리를 받는다.
TEST(GameplayDebuggerSubsystem_DigitsToggleTheRow) {
    ProbeGame scene;
    scene.Start();
    scene.Open();
    Array<GameplayDebuggerCategoryState> states(scene.allocator);
    REQUIRE(scene.Debugger().Categories(0, states));
    REQUIRE(states.Size() == 4);
    CHECK(states[0].name == "Slow" && states[0].slot == 0 && !states[0].isEnabled);
    CHECK(states[1].name == "Huge" && states[1].slot == 1);
    CHECK(states[2].name == "Probe" && states[2].slot == 3 && states[2].isEnabled);
    CHECK(states[2].keys.Size() == 2);
    CHECK(states[3].name == "Targeted" && states[3].slot == 21);
    CHECK(scene.Shows("0:Slow  1:Huge  3:Probe  \nTargeted  \n"));

    scene.Tap(Key::Numpad3);
    CHECK(scene.Debugger().FindReport(0, "Probe") == nullptr);
    CHECK(!DrawsShapes(scene));
    scene.Tap(Key::Numpad3);
    CHECK(scene.Debugger().FindReport(0, "Probe") != nullptr);
    // 빈 자리는 아무 일도 하지 않는다.
    scene.Tap(Key::Numpad9);

    // 두 줄을 넘기면 Targeted가 있는 줄이다. 앞으로 하나 더 가면 첫 줄이다.
    scene.Tap(Key::NumpadAdd);
    scene.Tap(Key::NumpadAdd);
    CHECK(scene.Shows("Slow  Huge  Probe  \n1:Targeted  \n"));
    scene.Tap(Key::Numpad1);
    CHECK(scene.Debugger().FindReport(0, "Targeted") == nullptr);
    scene.Tap(Key::NumpadAdd);
    CHECK(scene.Shows("0:Slow"));
    scene.Tap(Key::NumpadSubtract);
    CHECK(scene.Shows("1:Targeted"));
}

// 항목의 키는 켠 항목에 간다.
TEST(GameplayDebuggerSubsystem_PassesKeysToCategories) {
    ProbeGame scene;
    scene.Start();
    scene.Open();
    scene.Tap(Key::R);
    CHECK(probe.keyPresses == 1 && probe.lastKey == 0);
    scene.Press(Key::LeftShift);
    scene.Tap(Key::R);
    CHECK(probe.keyPresses == 2 && probe.lastKey == 1);
    scene.Release(Key::LeftShift);
    REQUIRE(scene.Debugger().SetCategoryEnabled(0, "Probe", false));
    scene.Tap(Key::R);
    CHECK(probe.keyPresses == 2);
}

// 상한을 넘긴 보고서는 그렇게 알린다.
TEST(GameplayDebuggerSubsystem_MarksIncompleteReports) {
    ProbeGame scene;
    scene.Start();
    REQUIRE(scene.Debugger().SetCategoryEnabled(0, "Huge", true));
    scene.Open();
    CHECK(scene.Shows("[CATEGORY: Huge]\n(incomplete)\n"));
}

// 화면이 나뉘면 플레이어마다 디버거가 따로 있다. 나간 플레이어의 디버거는 사라진다.
TEST(GameplayDebuggerSubsystem_KeepsPlayersApart) {
    ProbeGame scene;
    scene.Start();
    ObjectHandle second;
    REQUIRE(scene.Instance([&](GameInstance& instance) noexcept {
        const auto made = instance.CreateLocalPlayer(1);
        second = made ? made.Value() : ObjectHandle();
        return made.IsOk();
    }));
    REQUIRE(scene.Debugger().SetActive(1, true));
    REQUIRE(scene.Debugger().SetTarget(1, scene.own));
    scene.Frames(1);
    CHECK(!scene.Debugger().IsActive(0) && scene.Debugger().IsActive(1));
    CHECK(scene.Screen(0).IsEmpty() && !scene.Screen(1).IsEmpty());
    CHECK(scene.Screen(DebugViewNoPlayer).IsEmpty());
    CHECK(scene.Debugger().SetActive(2, true).Error() == ErrorCode::NotFound);

    REQUIRE(scene.Instance([&](GameInstance& instance) noexcept {
        return instance.RemoveLocalPlayer(second).IsOk();
    }));
    scene.Frames(1);
    CHECK(!scene.Debugger().IsActive(1));
    scene.Tap(Key::Apostrophe);
    CHECK(scene.Debugger().IsActive(0));
}

// 잇기 전과 끊은 뒤에는 쓸 수 없다. 끊으면 키도 게임 것이다.
TEST(GameplayDebuggerSubsystem_NeedsAGame) {
    ProbeGame scene;
    scene.Start(false);
    CHECK(scene.Debugger().SetActive(0, true).Error() == ErrorCode::NotReady);
    REQUIRE(scene.Instance([&](GameInstance& instance) noexcept {
        return scene.Debugger().Connect(instance, scene.catalog).IsOk() &&
               scene.Debugger().Connect(instance, scene.catalog).Error() ==
                   ErrorCode::AlreadyExists;
    }));
    scene.Open();
    CHECK(probe.collected == 1);
    scene.Debugger().Disconnect();
    CHECK(!scene.Debugger().IsActive(0));
    CHECK(scene.Debugger().SetTarget(0, scene.own).Error() == ErrorCode::NotReady);
    scene.Press(Key::Apostrophe);
    CHECK(scene.Controller([](PlayerController& value) noexcept {
        return value.PlayerInput().WasPressed(Key::Apostrophe);
    }));
    CHECK(scene.Screen().IsEmpty());
}

// 켠 채로 게임을 끝내도 된다.
TEST(GameplayDebuggerSubsystem_ShutsDownWhileOpen) {
    ProbeGame scene;
    scene.Start();
    scene.Open();
    scene.Stop();
    CHECK(probe.collected == 1);
}

} // namespace rocks::test::gameplay_debugger_subsystem_tests_file
#endif // ROCKS_DEBUG_DRAWING
