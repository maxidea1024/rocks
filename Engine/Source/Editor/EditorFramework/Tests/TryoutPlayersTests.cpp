#include "../Private/Shell/TryoutPlayers.h"
#include "../../EditorBackend/Tests/TryoutSessionTestSupport.h"
#include "TryoutWindowTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Engine/Engine.h>
#include <Localization/Loc.h>
#include <Projects/ProjectPluginSet.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

// Tryout 플레이어 여럿의 시험이다(Docs/Design/RocksStrata 55.4절): 플레이어마다 Engine과 World가
// 하나씩이고, 시작·멈춤·끝을 함께 하고, 둘째부터는 옆에 창을 연다.
namespace tryout_players_tests_file {

using namespace rocks;
using namespace asset_test;
using namespace tryout_session_test;
using namespace tryout_window_test;
using editor::TryoutActivity;
using editor::TryoutExtension;
using editor::TryoutPlayer;
using editor::TryoutPlayers;
using editor::TryoutPlayerServices;
using editor::TryoutPlayersStart;

namespace {

constexpr ContextId PlayersEditContext{0x545259504C59ull, 1};
constexpr const char* PlayersLevelName = "PlayersMain";

// 만든 순서로 세는 Engine Subsystem이다. failAt번째의 시작을 실패하게 할 수 있다.
class PlayersProbeSubsystem final : public EngineSubsystem {
public:
    static EngineSubsystemType Type() noexcept {
        EngineSubsystemType type;
        type.key = SubsystemKeyOf<PlayersProbeSubsystem>();
        type.name = "TryoutPlayersProbe";
        type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<EngineSubsystem>> {
            auto created = UniquePtr<PlayersProbeSubsystem>::TryMake(allocator);
            if (!created) {
                return Result<UniquePtr<EngineSubsystem>>::Failure(created.Error());
            }

            return Result<UniquePtr<EngineSubsystem>>::Success(
                UniquePtr<EngineSubsystem>(Move(created.Value())));
        };
        return type;
    }

    Result<void> Initialize(Engine&) noexcept override {
        ++made;
        return made == failAt ? Result<void>::Failure(ErrorCode::CapacityExceeded)
                              : Result<void>::Success();
    }

    inline static uint32 made = 0;
    inline static uint32 failAt = 0;
};

// 게임이 올라갈 빈 레벨의 본문이다.
struct EmptyLevel {
    explicit EmptyLevel(AssetEnv& env) noexcept : body(env.allocator) {
        if (!RegisterWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules)) {
            return;
        }

        WorldDesc desc;
        desc.name = "TryoutPlayersEdit";
        desc.kind = WorldKind::Editor;
        desc.context = PlayersEditContext;
        World edit(env.allocator, env.types, desc);
        if (!edit.Initialize()) {
            return;
        }

        const auto level = edit.CreateLevel(PlayersLevelName);
        ready = level && SyncLevelsForTryout(edit) &&
                EncodeLevelForTryout(env.allocator, edit, level.Value(), body);
        CHECK(edit.Shutdown());
    }

    TryoutLevelBody body;
    bool ready = false;
};

struct PlayersRig {
    PlayersRig() noexcept
        : empty(env), level(env.allocator, {}), layout(env.allocator), extensions(env.allocator),
          players(env.allocator, {.modules = test::ProcessModules(),
                                  .level = level,
                                  .names = env.names,
                                  .tags = nullptr,
                                  .layout = layout,
                                  .plugins = plugins,
                                  .extensions = extensions,
                                  .activity = activity}) {
        PlayersProbeSubsystem::made = 0;
        PlayersProbeSubsystem::failAt = 0;
        auto registered = extensions.RegisterTryoutExtension(
            {.owner = "Probe",
             .subsystem = PlayersProbeSubsystem::Type(),
             .started =
                 Delegate<void(Engine&)>::CreateLambda([this](Engine&) noexcept { ++started; }),
             .ending =
                 Delegate<void(Engine&)>::CreateLambda([this](Engine&) noexcept { ++ended; })});
        ready = env.Ready() && empty.ready && group.held && registered &&
                layout.Initialize({}, "Engine");
        if (registered) {
            token = Move(registered.Value());
        }
    }

    ~PlayersRig() noexcept {
        players.Finish();
    }

    Result<void> Start(int32 count, ui::UiWindowSet* windows = nullptr) noexcept {
        TryoutPlayersStart start;
        start.first.mapName = PlayersLevelName;
        start.first.fixedFrameDeltaSeconds = SessionFrameSeconds;
        start.first.play = play;
        start.windows = windows;
        start.count = count;
        TryoutLevelBody body(env.allocator);
        CHECK(CopyTryoutLevelBody(empty.body, body));
        activity.ticking = true;
        Result<void> result = players.Start(Move(start), Move(body));
        activity.ticking = false;
        return result;
    }

    // 셸 프레임 하나다.
    void Tick() noexcept {
        players.LeaveEndingGames();
        activity.ticking = true;
        players.Step();
        activity.ticking = false;
        players.FollowWorlds();
    }

    uint64 FramesOf(int32 index) noexcept {
        return players.At(index).Session()->Frames();
    }

    // 플레이어의 World가 흐른 시간이다.
    double WorldSecondsOf(int32 index) noexcept {
        World* const world = players.At(index).WorldSource().GetWorld();
        CHECK(world != nullptr);
        return world != nullptr ? world->Clock().GameTimeSeconds() : 0.0;
    }

    AssetEnv env;
    EmptyLevel empty;
    EngineGroupHold group;
    editor::EditorLevelSession level;
    ProjectLayout layout;
    ProjectPluginSet plugins;
    editor::ShellExtensions extensions;
    editor::ShellExtensionToken token;
    TryoutActivity activity;
    editor::TryoutPlaySettings play;
    TryoutPlayers players;
    uint32 started = 0;
    uint32 ended = 0;
    bool ready = false;
};

} // namespace

// 플레이어마다 Engine과 World가 따로다. 프레임은 셸 프레임마다 하나씩 돈다.
TEST(TryoutPlayers_RunsAGameForEach) {
    PlayersRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.Start(3));
    CHECK(rig.players.Count() == 3 && rig.started == 3);
    CHECK(rig.players.HasSession() && rig.players.IsRunning() && !rig.players.IsPaused());
    CHECK(rig.Start(1).Error() == ErrorCode::Busy);
    CHECK(rig.players.Count() == 3);

    rig.Tick();
    for (int32 index = 0; index < 3; ++index) {
        TryoutPlayer& player = rig.players.At(index);
        REQUIRE(player.IsRunning() && player.WorldSource().GetWorld() != nullptr);
        CHECK(rig.FramesOf(index) == 1);
        for (int32 before = 0; before < index; ++before) {
            TryoutPlayer& other = rig.players.At(before);
            CHECK(player.Session()->Id() != other.Session()->Id());
            CHECK(player.Session()->GetEngine() != other.Session()->GetEngine());
            CHECK(player.WorldSource().GetWorld() != other.WorldSource().GetWorld());
        }
    }

    CHECK(&rig.players.Primary() == &rig.players.At(0));
    CHECK(rig.players.UsesExtension(rig.extensions.TryoutExtensionHandleAt(0)));

    rig.players.RequestStop();
    rig.Tick();
    CHECK(!rig.players.HasSession() && rig.ended == 3);

    // 다시 시작하면 앞에서 만든 플레이어를 쓴다. 이번에 없는 플레이어는 세지 않는다.
    TryoutPlayer* const second = &rig.players.At(1);
    REQUIRE(rig.Start(2));
    CHECK(rig.players.Count() == 2 && &rig.players.At(1) == second && rig.started == 5);
    rig.players.Finish();
    CHECK(!rig.players.HasSession() && rig.ended == 5);

    // 수는 범위로 맞춘다.
    REQUIRE(rig.Start(0));
    CHECK(rig.players.Count() == 1);
}

// 멈춤, 한 프레임 가기, 이어 가기를 함께 한다.
TEST(TryoutPlayers_PausesTogether) {
    PlayersRig rig;
    REQUIRE(rig.ready && rig.Start(2));
    rig.Tick();
    rig.players.SetPaused(true);
    CHECK(rig.players.IsPaused() && rig.players.IsRunning());
    rig.Tick();
    const double first = rig.WorldSecondsOf(0);
    const double second = rig.WorldSecondsOf(1);
    rig.Tick();
    CHECK(rig.WorldSecondsOf(0) == first && rig.WorldSecondsOf(1) == second);

    rig.players.AdvanceFrame();
    rig.Tick();
    CHECK(rig.WorldSecondsOf(0) > first && rig.WorldSecondsOf(1) > second);
    const double stepped = rig.WorldSecondsOf(1);
    rig.Tick();
    CHECK(rig.WorldSecondsOf(1) == stepped);

    // 하나만 돌면 멈춘 것이 아니다. 다시 멈추면 모두 멈춘다.
    rig.players.At(1).SetPaused(false, false);
    CHECK(!rig.players.IsPaused());
    // 시계는 게임마다 하나라 남의 게임이 흘러도 그대로다.
    const double held = rig.WorldSecondsOf(0);
    rig.Tick();
    CHECK(rig.WorldSecondsOf(0) == held && rig.WorldSecondsOf(1) > stepped);
    rig.players.SetPaused(true);
    CHECK(rig.players.IsPaused());
    rig.players.SetPaused(false);
    rig.Tick();
    CHECK(!rig.players.IsPaused() && rig.WorldSecondsOf(0) > first);
}

// 한 게임이 끝나면 같은 셸 프레임에 모두 끝난다.
TEST(TryoutPlayers_OneEndingEndsAll) {
    PlayersRig rig;
    REQUIRE(rig.ready && rig.Start(3));
    rig.Tick();
    rig.players.At(1).RequestStop();
    CHECK(rig.players.IsRunning());
    rig.Tick();
    CHECK(!rig.players.HasSession() && !rig.players.IsRunning() && rig.ended == 3);
}

// 하나가 시작하지 못하면 앞에 시작한 것도 끝난다. 그 뒤 다시 시작할 수 있다.
TEST(TryoutPlayers_FailedStartEndsTheOthers) {
    PlayersRig rig;
    REQUIRE(rig.ready);
    PlayersProbeSubsystem::failAt = 2;
    const Result<void> failed = rig.Start(3);
    CHECK(!failed && failed.Error() == ErrorCode::CapacityExceeded);
    // 셋째는 만들지 않는다.
    CHECK(rig.players.Count() == 2 && PlayersProbeSubsystem::made == 2 && rig.started == 1);
    rig.Tick();
    CHECK(!rig.players.HasSession() && rig.ended == 1);

    PlayersProbeSubsystem::failAt = 0;
    REQUIRE(rig.Start(2));
    rig.Tick();
    CHECK(rig.players.IsRunning());
}

namespace {

// 가짜 창을 쓰는 창 집합이다. 셸 Tryout처럼 listener를 플레이어에 넘긴다.
struct PlayersWindows final : ui::UiWindowSetListener {
    explicit PlayersWindows(PlayersRig& owner) noexcept
        : rig(owner), renderer(rig.env.allocator), icons(rig.env.allocator, renderer),
          windows(rig.env.allocator, renderer, {}, icons, {}) {
        for (const StringView path : IconPaths) {
            REQUIRE(icons.Register(
                path, {reinterpret_cast<const uint8*>(IconSvg.Data()), IconSvg.ByteCount()}));
        }

        primary.width = 640;
        primary.height = 480;
        auto root = SharedPtr<ui::Overlay>::TryMake(rig.env.allocator, rig.env.allocator);
        auto native = UniquePtr<DesktopWindow>::TryMake(rig.env.allocator, primary);
        REQUIRE(root && native);
        REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(native.Value())), root.Value(),
                            Invariant("Primary")));
        REQUIRE(windows.AddListener(*this));
        windows.SetFrameUpdate(Delegate<void()>::CreateLambda([this]() noexcept { rig.Tick(); }));
    }

    ~PlayersWindows() noexcept override {
        rig.players.Finish();
        rig.players.DetachWindows();
        windows.RemoveListener(*this);
    }

    // 플레이어의 창을 가짜로 만든다. 플레이어를 만든 뒤에 부른다.
    void FakeWindow(int32 index) noexcept {
        WindowRecord* const record = &records[index];
        rig.players.At(index).Window().SetWindowMaker(
            editor::TryoutGameWindow::WindowMaker::CreateLambda(
                [record](Allocator& from, const platform::WindowDesc& desc) noexcept
                    -> Result<UniquePtr<platform::Window>> {
                    using Out = Result<UniquePtr<platform::Window>>;
                    *record = WindowRecord{};
                    record->desc = desc;
                    record->position = desc.desktopPosition;
                    record->width = desc.width;
                    record->height = desc.height;
                    auto made = UniquePtr<DesktopWindow>::TryMake(from, *record);
                    return made ? Out::Success(UniquePtr<platform::Window>(Move(made.Value())))
                                : Out::Failure(made.Error());
                }));
    }

    bool Frames(uint32 count) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            if (!windows.Step()) {
                return false;
            }
        }

        return true;
    }

    bool ShouldCloseWindow(ui::UiWindow& window) noexcept override {
        TryoutPlayer* const player = rig.players.FindByWindow(window);
        return player != nullptr && player->Window().ShouldClose(window);
    }

    void OnWindowRemoved(ui::UiWindow& window) noexcept override {
        if (TryoutPlayer* const player = rig.players.FindByWindow(window); player != nullptr) {
            player->Window().OnRemoved(window);
        }
    }

    static constexpr StringView IconPaths[] = {
        "CoreWidgets/Window/Minimize",       "CoreWidgets/Window/Maximize",
        "CoreWidgets/Window/Restore",        "CoreWidgets/Window/Close",
        "CoreWidgets/Window/ExitFullscreen", "Common/RocksLogo"};
    static constexpr StringView IconSvg =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\" "
        "viewBox=\"0 0 16 16\"><rect x=\"0\" y=\"0\" width=\"16\" height=\"16\" "
        "fill=\"#FFFFFF\"/></svg>";

    PlayersRig& rig;
    ui::NullUiRenderer renderer;
    ui::VectorImageAtlas icons;
    WindowRecord primary;
    WindowRecord records[editor::TryoutMaxPlayers];
    ui::UiWindowSet windows;
};

} // namespace

// 둘째부터는 설정의 플레이어 크기로 옆에 창을 연다. 옮긴 자리는 다음 시작까지 기억한다. 모두 보인
// 뒤 주 창이 앞으로 온다.
TEST(TryoutPlayers_OpensWindowsBeside) {
    PlayersRig rig;
    REQUIRE(rig.ready && rig.Start(3));
    rig.players.Finish();
    rig.play.playerWindowWidth = 400;
    rig.play.playerWindowHeight = 300;
    PlayersWindows bench(rig);
    bench.FakeWindow(1);
    bench.FakeWindow(2);

    REQUIRE(rig.Start(3, &bench.windows));
    CHECK(!rig.players.At(0).Window().IsOpen());
    REQUIRE(rig.players.At(1).Window().IsOpen() && rig.players.At(2).Window().IsOpen());
    REQUIRE(bench.Frames(6));
    CHECK(rig.players.At(1).Window().IsShown() && rig.players.At(2).Window().IsShown());
    CHECK(bench.records[1].shows == 1 && bench.records[2].shows == 1 && bench.primary.shows == 1);
    const Optional<editor::TryoutWindowPlacement> first =
        rig.players.At(1).Window().RequestedPlacement();
    const Optional<editor::TryoutWindowPlacement> next =
        rig.players.At(2).Window().RequestedPlacement();
    REQUIRE(first && next);
    CHECK(first->size == IntVec2(400, 300) && next->size == IntVec2(400, 300));
    CHECK(next->position.x >= first->position.x + 400 && next->position.y == first->position.y);
    CHECK(rig.players.FindByWindow(*rig.players.At(2).Window().Window()) == &rig.players.At(2));
    CHECK(rig.players.FindByWindow(*bench.windows.Primary()) == nullptr);

    // 둘째 창을 옮기고 끝낸다.
    const IntVec2 moved{bench.records[1].position.x + 33, bench.records[1].position.y + 21};
    bench.records[1].position = moved;
    rig.players.RequestStop();
    REQUIRE(bench.Frames(2));
    CHECK(!rig.players.HasSession() && bench.records[1].destroyed && bench.records[2].destroyed);
    CHECK(bench.windows.Primary() != nullptr);

    REQUIRE(rig.Start(2, &bench.windows));
    const Optional<editor::TryoutWindowPlacement> again =
        rig.players.At(1).Window().RequestedPlacement();
    REQUIRE(again);
    CHECK(again->position == IntVec2(first->position.x + 33, first->position.y + 21));
}

} // namespace tryout_players_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
