#include "../Private/Shell/ShellPreviewText.h"
#include "../Private/Shell/TryoutPlayers.h"
#include "../../EditorBackend/Tests/TryoutSessionTestSupport.h"
#include "../../../Runtime/UiWorld/Tests/FixedTextShaper.h"
#include "ShellLocalizationTestSupport.h"
#include "TryoutWindowTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellTryoutSession.h>
#include <EditorFramework/Shell/TryoutViewports.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Projects/ProjectPluginSet.h>
#include <TextCatalog/TextService.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Streaming/StreamingSource.h>
#include <World/World.h>

// Tryout 플레이어 여럿의 시험이다(Docs/Design/RocksStrata 57.4절): 플레이어마다 Engine과 World가
// 하나씩이고, 시작·멈춤·끝을 함께 하고, 둘째부터는 옆에 창을 연다. 게임 코드와 게임 UI의 글은
// 미리보기 언어이고 셸 창의 글은 에디터 언어다(Docs/Design/Localization 8.4절).
namespace tryout_players_tests_file {

using namespace rocks;
using namespace asset_test;
using namespace tryout_session_test;
using namespace tryout_window_test;
using editor::ShellTryoutSession;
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

// 레벨에 놓은 Actor의 Entity ID다.
constexpr Guid PlacedEntity{0x5452594F55543031ull, 0x506C616365644131ull};

// 게임이 올라갈 레벨의 본문이다. Actor 하나를 놓았다.
struct PlayersLevel {
    explicit PlayersLevel(AssetEnv& env) noexcept : body(env.allocator) {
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
        SpawnParams placed;
        placed.entityGuid = PlacedEntity;
        if (level) {
            placed.level = level.Value();
        }

        ready = level && edit.SpawnActor<Actor>(placed) && SyncLevelsForTryout(edit) &&
                EncodeLevelForTryout(env.allocator, edit, level.Value(), body);
        CHECK(edit.Shutdown());
    }

    TryoutLevelBody body;
    bool ready = false;
};

// 정한 자리를 보는 편집 화면이다.
class EditorCameraSlot final : public editor::TryoutViewportSlot {
public:
    Result<void> ShowTryoutView(const SharedPtr<ui::Element>&,
                                const SharedPtr<ui::Element>&) noexcept override {
        return Result<void>::Success();
    }

    void HideTryoutView() noexcept override {
    }

    bool CanEjectTryoutView() const noexcept override {
        return true;
    }

    editor::TryoutViewPoint EjectedViewPoint() const noexcept override {
        return {.location = Location};
    }

    static constexpr Vec3d Location{100.0, 200.0, 300.0};
};

struct PlayersRig {
    PlayersRig() noexcept : PlayersRig(nullptr) {
    }

    // preview는 게임 글의 번역 서비스다(null이면 에디터 언어).
    explicit PlayersRig(TextService* preview) noexcept
        : placed(env), level(env.allocator, {}), layout(env.allocator), extensions(env.allocator),
          players(env.allocator, {.modules = test::ProcessModules(),
                                  .level = level,
                                  .names = env.names,
                                  .tags = nullptr,
                                  .layout = layout,
                                  .plugins = plugins,
                                  .extensions = extensions,
                                  .activity = activity,
                                  .preview = preview}) {
        PlayersProbeSubsystem::made = 0;
        PlayersProbeSubsystem::failAt = 0;
        auto registered = extensions.RegisterTryoutExtension(
            {.owner = "Probe",
             .subsystem = PlayersProbeSubsystem::Type(),
             .started = Delegate<void(Engine&)>::CreateLambda([this](Engine&) noexcept {
                 ++started;
                 startedText = DefaultTextContextProvider();
             }),
             .ending = Delegate<void(Engine&)>::CreateLambda([this](Engine&) noexcept {
                 ++ended;
                 endingText = DefaultTextContextProvider();
             })});
        ready = env.Ready() && placed.ready && group.held && registered &&
                layout.Initialize({}, "Engine");
        if (registered) {
            token = Move(registered.Value());
        }
    }

    ~PlayersRig() noexcept {
        players.Finish();
    }

    // firstInWindow면 주 플레이어도 새 창에서 돈다.
    Result<void> Start(int32 count, ui::UiWindowSet* windows = nullptr,
                       bool firstInWindow = false) noexcept {
        TryoutPlayersStart start;
        start.first.mapName = PlayersLevelName;
        start.first.fixedFrameDeltaSeconds = SessionFrameSeconds;
        start.first.play = play;
        start.first.simulate = simulate;
        start.first.screen.viewports = viewports;
        start.first.screen.ui = ui;
        start.first.newWindow = firstInWindow ? windows : nullptr;
        start.windows = windows;
        start.count = count;
        TryoutLevelBody body(env.allocator);
        CHECK(CopyTryoutLevelBody(placed.body, body));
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
    PlayersLevel placed;
    EngineGroupHold group;
    editor::EditorLevelSession level;
    ProjectLayout layout;
    ProjectPluginSet plugins;
    editor::ShellExtensions extensions;
    editor::ShellExtensionToken token;
    TryoutActivity activity;
    editor::TryoutPlaySettings play;
    // 주 플레이어의 자리다.
    editor::TryoutViewports* viewports = nullptr;
    // 게임 UI를 그릴 재료다(비면 그리지 않는다).
    editor::TryoutGameUiArgs ui;
    bool simulate = false;
    TryoutPlayers players;
    uint32 started = 0;
    uint32 ended = 0;
    // 마지막 시작 알림과 끝 알림이 본 기본 번역 공급자다.
    const TextContextProvider* startedText = nullptr;
    const TextContextProvider* endingText = nullptr;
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

// 편집 카메라 자리의 스트리밍 소스 수다.
usize CountCameraSources(Allocator& allocator, TryoutPlayer& player) noexcept {
    World* world = nullptr;
    (void)player.Session()->Client()->WithInstance(
        [&world](GameInstance& instance) noexcept { world = instance.CurrentWorld(); });
    Array<StreamingSource> sources(allocator);
    if (world == nullptr || !world->CollectStreamingSources(sources)) {
        CHECK(false);
        return 0;
    }

    usize count = 0;
    for (const StreamingSource& source : sources) {
        count += source.location == EditorCameraSlot::Location ? 1 : 0;
    }

    return count;
}

// Simulate는 첫 프레임이 돌기 전부터 편집 카메라 둘레의 셀을 읽는다(54.6절 7). 여느 시작은 읽지
// 않는다.
TEST(TryoutPlayers_SimulateStreamsAroundTheEditorCamera) {
    PlayersRig rig;
    REQUIRE(rig.ready);
    editor::TryoutViewports viewports(rig.env.allocator);
    EditorCameraSlot slot;
    REQUIRE(viewports.Add(slot));
    rig.viewports = &viewports;
    for (const bool simulate : {true, false}) {
        rig.simulate = simulate;
        REQUIRE(rig.Start(1));
        CHECK(CountCameraSources(rig.env.allocator, rig.players.Primary()) == (simulate ? 1 : 0));
        rig.Tick();
        if (simulate) {
            rig.players.Primary().StartEjected();
            CHECK(viewports.IsEjected());
        }

        CHECK(CountCameraSources(rig.env.allocator, rig.players.Primary()) == (simulate ? 1 : 0));
        rig.players.Finish();
    }

    viewports.Remove(slot);
}

usize CountActors(World& world) noexcept {
    usize count = 0;
    world.ForEachActor([&count](ObjectHandle) noexcept { ++count; });
    return count;
}

// 본문 사본으로 시작한 게임들은 같은 레벨에서 시작하고, 한 게임이 바꾼 것은 다른 게임에 보이지
// 않는다.
TEST(TryoutPlayers_StartFromTheSameLevel) {
    PlayersRig rig;
    REQUIRE(rig.ready && rig.Start(3));
    rig.Tick();
    World* worlds[3]{};
    ObjectHandle placed[3]{};
    for (int32 index = 0; index < 3; ++index) {
        worlds[index] = rig.players.At(index).WorldSource().GetWorld();
        REQUIRE(worlds[index] != nullptr);
        placed[index] = worlds[index]->FindActorByEntityId(PlacedEntity);
        REQUIRE(!placed[index].IsNull());
        CHECK(CountActors(*worlds[index]) == CountActors(*worlds[0]));
    }

    REQUIRE(worlds[1]->DestroyActor(placed[1]));
    rig.Tick();
    CHECK(worlds[1]->FindActorByEntityId(PlacedEntity).IsNull());
    CHECK(worlds[0]->FindActorByEntityId(PlacedEntity) == placed[0]);
    CHECK(worlds[2]->FindActorByEntityId(PlacedEntity) == placed[2]);
}

// 바깥의 일은 도는 게임마다 한 번씩 닿는다.
TEST(TryoutPlayers_ReachesEverySession) {
    PlayersRig rig;
    REQUIRE(rig.ready);
    Engine* reached[3]{};
    ShellTryoutSession sessions[3]{};
    uint32 count = 0;
    const auto run = Delegate<void(Engine&, const ShellTryoutSession&)>::CreateLambda(
        [&](Engine& engine, const ShellTryoutSession& session) noexcept {
            if (count < 3) {
                reached[count] = &engine;
                sessions[count] = session;
            }

            ++count;
        });
    CHECK(rig.players.RunInEverySession(run).Error() == ErrorCode::NotReady);
    REQUIRE(rig.Start(3));
    rig.Tick();
    REQUIRE(rig.players.RunInEverySession(run));
    CHECK(count == 3);
    for (int32 index = 0; index < 3; ++index) {
        CHECK(reached[index] == rig.players.At(index).Session()->GetEngine());
        CHECK(sessions[index].player == index && sessions[index].playerCount == 3 &&
              !sessions[index].isPaused);
    }

    CHECK(sessions[0].id != 0 && sessions[0].id != sessions[1].id &&
          sessions[1].id != sessions[2].id && sessions[0].id != sessions[2].id);
    const uint32 lastId = sessions[2].id;

    // 프레임 안이면 아무 게임에도 닿지 않는다. 끝내기를 요청한 게임은 건너뛴다.
    rig.activity.ticking = true;
    CHECK(rig.players.RunInEverySession(run).Error() == ErrorCode::Busy);
    rig.activity.ticking = false;
    CHECK(count == 3);
    rig.players.At(1).RequestStop();
    REQUIRE(rig.players.RunInEverySession(run));
    CHECK(count == 5);
    rig.players.RequestStop();
    CHECK(rig.players.RunInEverySession(run).Error() == ErrorCode::NotReady);

    // 다시 시작한 게임은 새 번호다.
    rig.players.Finish();
    REQUIRE(rig.Start(1));
    rig.Tick();
    rig.players.SetPaused(true);
    rig.Tick();
    count = 0;
    REQUIRE(rig.players.RunInEverySession(run));
    CHECK(count == 1 && sessions[0].id > lastId && sessions[0].playerCount == 1 &&
          sessions[0].isPaused);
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
        auto content = SharedPtr<ui::Overlay>::TryMake(rig.env.allocator, rig.env.allocator);
        auto native = UniquePtr<DesktopWindow>::TryMake(rig.env.allocator, primary);
        REQUIRE(content && native);
        root = Move(content.Value());
        REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(native.Value())), root,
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

    // ShellTryout처럼 사용자가 어느 창이든 닫으면 모두 끝낸다.
    Result<void> OnWindowClosing(ui::UiWindow& window, bool closeRequested) noexcept override {
        TryoutPlayer* const player = rig.players.FindByWindow(window);
        if (player == nullptr || !player->Window().IsOpen() || !closeRequested) {
            return Result<void>::Success();
        }

        rig.players.RequestStop();
        return Result<void>::Failure(ErrorCode::Busy);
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
    // 주 창의 내용이다.
    SharedPtr<ui::Overlay> root;
    ui::UiWindowSet windows;
};

} // namespace

// 둘째부터는 설정의 플레이어 크기로 옆에 창을 연다. 옮긴 자리는 다음 시작까지 기억한다. 에디터의 주
// 창은 앞으로 가져오지 않는다(새 창이 가려진다).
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
    CHECK(bench.records[1].shows == 1 && bench.records[2].shows == 2 && bench.primary.shows == 0);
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

    // 창을 넓히면 옮긴 창은 그 자리에, 옮기지 않은 셋째 창은 새 크기로 그 옆에 놓는다.
    rig.play.playerWindowWidth = 500;
    REQUIRE(rig.Start(3, &bench.windows));
    const Optional<editor::TryoutWindowPlacement> again =
        rig.players.At(1).Window().RequestedPlacement();
    const Optional<editor::TryoutWindowPlacement> beside =
        rig.players.At(2).Window().RequestedPlacement();
    REQUIRE(again && beside);
    CHECK(again->position == IntVec2(first->position.x + 33, first->position.y + 21));
    CHECK(beside->position.x >= again->position.x + 500);
}

namespace {

// 시험 문구 하나의 원문 파일과 한국어 번역 파일이다.
constexpr StringView GreetingSource = "Hello";
constexpr StringView GreetingKorean = "\uC548\uB155";
constexpr StringView GreetingSourceFile =
    "{\n  format: 1,\n  culture: \"en\",\n  domain: \"Game\",\n  texts: {\n"
    "    \"TryoutPlayersTest.Greeting\": { source: \"Hello\" },\n  },\n}\n";
constexpr StringView GreetingKoreanFile =
    "{\n  format: 1,\n  culture: \"ko\",\n  domain: \"Game\",\n  texts: {\n"
    "    \"TryoutPlayersTest.Greeting\": { text: \"\uC548\uB155\", translatedFrom: \"Hello\" },\n"
    "  },\n}\n";

// 언어가 바뀌면 다시 푸는 글이다.
SharedPtr<ui::TextLabel> MakeGreeting(Allocator& allocator,
                                      const SharedPtr<ui::TextShaper>& shaper) noexcept {
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator, allocator);
    if (!label || !label.Value()->BindText(Loc("TryoutPlayersTest.Greeting", "Hello"), shaper,
                                           ui::FontStyle{})) {
        return {};
    }

    return Move(label.Value());
}

} // namespace

// 게임의 시작, 프레임 밖 호출, 끝, 게임 UI 그리기는 미리보기 언어로 풀고, 그 밖과 셸 창은 에디터
// 언어 그대로다. 두 UI가 셰이퍼를 나눠 써도 섞이지 않는다.
TEST(TryoutPlayers_GameTextUsesThePreviewLanguage) {
    editor::localizationtest::ShellLocalizationRoot folder;
    REQUIRE(folder.created && folder.MakeFolder("en") && folder.MakeFolder("ko"));
    REQUIRE(folder.Write("en/Game.json5", GreetingSourceFile));
    REQUIRE(folder.Write("ko/Game.json5", GreetingKoreanFile));
    const StringView roots[] = {folder.View()};
    TextServiceDesc desc;
    desc.roots = Span<const StringView>(roots);
    auto preview = TextService::Create(desc);
    REQUIRE(preview && editor::ApplyPreviewCulture(*preview.Value(), "ko"));
    REQUIRE(preview.Value()->Culture() == "ko");
    TextContextProvider* const game = preview.Value().Get();
    SourceTextContextProvider editorText;
    const TextContextProviderScope installed(&editorText);

    PlayersRig rig(preview.Value().Get());
    REQUIRE(rig.ready && rig.Start(1));
    CHECK(rig.startedText == game && DefaultTextContextProvider() == &editorText);
    rig.players.Finish();
    CHECK(rig.endingText == game && DefaultTextContextProvider() == &editorText);

    // 새 창에서 게임 UI를 그린다.
    PlayersWindows bench(rig);
    bench.windows.SetTextContextProvider(&editorText);
    bench.FakeWindow(0);
    auto shared = SharedPtr<ui::FixedTextShaper>::TryMake(rig.env.allocator, rig.env.allocator);
    REQUIRE(shared);
    const SharedPtr<ui::TextShaper> shaper(shared.Value());
    rig.ui = {.renderer = &bench.renderer, .shaper = shaper};
    const SharedPtr<ui::TextLabel> shellLabel = MakeGreeting(rig.env.allocator, shaper);
    REQUIRE(shellLabel && bench.root && bench.root->TryAddSlot(shellLabel, 0));
    rig.endingText = nullptr;
    REQUIRE(rig.Start(1, &bench.windows, true));

    TryoutPlayer& player = rig.players.Primary();
    const SharedPtr<ui::TextLabel> gameLabel = MakeGreeting(rig.env.allocator, shaper);
    REQUIRE(gameLabel);
    const TextContextProvider* insideText = nullptr;
    bool placed = false;
    REQUIRE(player.RunInSession(Delegate<void(Engine&)>::CreateLambda([&](Engine&) noexcept {
        insideText = DefaultTextContextProvider();
        GameViewportUi* const viewport = player.Screen()->Input().Viewport();
        placed = viewport != nullptr &&
                 viewport->FullScreenLayer()->TryAddSlot(
                     gameLabel, {.anchorMax = Vec2(1.0f, 1.0f), .offset = Vec4()});
    })));
    CHECK(insideText == game && DefaultTextContextProvider() == &editorText);
    REQUIRE(placed);

    REQUIRE(bench.Frames(3));
    REQUIRE(player.Window().IsOpen());
    ui::UiDrawBuffer buffer(rig.env.allocator);
    player.DrawUi(*player.Window().Window(), buffer, bench.windows.FontContentRevision());
    CHECK(buffer.Passes().Size() == 1);
    CHECK(gameLabel->GetText() == GreetingKorean);
    CHECK(shellLabel->GetText() == GreetingSource);

    // 게임이 그린 뒤에 셸이 다시 배치해도 서로의 언어를 바꾸지 않는다.
    REQUIRE(bench.Frames(1));
    CHECK(gameLabel->GetText() == GreetingKorean);
    CHECK(shellLabel->GetText() == GreetingSource);

    // 끝 알림은 프레임 안에서 온다.
    buffer.Clear();
    rig.players.RequestStop();
    REQUIRE(bench.Frames(1));
    CHECK(!rig.players.HasSession() && rig.endingText == game);
    CHECK(DefaultTextContextProvider() == &editorText);
}

// 마지막 플레이어의 창이 앞으로 온다. 어느 창이든 닫으면 모두 끝난다.
TEST(TryoutPlayers_ClosingAWindowEndsAll) {
    PlayersRig rig;
    REQUIRE(rig.ready && rig.Start(3));
    rig.players.Finish();
    PlayersWindows bench(rig);
    for (int32 index = 0; index < 3; ++index) {
        bench.FakeWindow(index);
    }

    REQUIRE(rig.Start(3, &bench.windows, true));
    REQUIRE(bench.Frames(6));
    CHECK(bench.records[0].shows == 1 && bench.records[1].shows == 1 &&
          bench.records[2].shows == 2 && bench.primary.shows == 0);

    bench.records[1].closeRequested = true;
    REQUIRE(bench.Frames(3));
    CHECK(!rig.players.HasSession());
    CHECK(bench.records[0].destroyed && bench.records[1].destroyed && bench.records[2].destroyed);
    CHECK(bench.windows.Primary() != nullptr);
}

// Game Gets Mouse Control이면 마지막 플레이어만 키보드를 받는다. 주 플레이어가 새 창에서 돌아도,
// viewport에서 돌아도 그렇다(UE GiveFocusToLastClientPIEViewport).
TEST(TryoutPlayers_StartFocusesTheLastGame) {
    PlayersRig rig;
    REQUIRE(rig.ready && rig.Start(3));
    rig.players.Finish();
    PlayersWindows bench(rig);
    for (int32 index = 0; index < 3; ++index) {
        bench.FakeWindow(index);
    }

    const auto focused = [&rig](int32 index) noexcept {
        return rig.players.At(index).Screen()->Input().IsFocused();
    };
    for (const bool firstInWindow : {true, false}) {
        rig.play.gameGetsMouseControl = true;
        REQUIRE(rig.Start(3, &bench.windows, firstInWindow));
        REQUIRE(bench.Frames(8));
        CHECK(!focused(0) && !focused(1) && focused(2));
        rig.players.RequestStop();
        REQUIRE(bench.Frames(3));
        REQUIRE(!rig.players.HasSession());
    }

    rig.play.gameGetsMouseControl = false;
    REQUIRE(rig.Start(3, &bench.windows, true));
    REQUIRE(bench.Frames(8));
    CHECK(!focused(0) && !focused(1) && !focused(2));
}

// 설정을 켜면 게임패드는 초점이 있는 게임의 다음 게임이 받는다. 끄면 초점이 있는 게임이 받는다.
TEST(TryoutPlayers_RoutesGamepadsToTheNextGame) {
    PlayersRig rig;
    REQUIRE(rig.ready && rig.Start(3));
    rig.players.Finish();
    PlayersWindows bench(rig);
    for (int32 index = 0; index < 3; ++index) {
        bench.FakeWindow(index);
    }

    const auto takes = [&rig](int32 index) noexcept {
        return rig.players.At(index).Screen()->Input().TakesGamepads();
    };
    const auto focus = [&rig](int32 index, bool focused) noexcept {
        const auto& view = rig.players.At(index).Screen()->View();
        ui::Application* const app = view ? ui::Application::Find(*view) : nullptr;
        return app != nullptr &&
               app->SetFocus(0, focused ? SharedPtr<ui::Element>(view) : SharedPtr<ui::Element>{})
                   .IsOk();
    };

    rig.play.routeGamepadToSecondPlayer = true;
    REQUIRE(rig.Start(3, &bench.windows, true));
    REQUIRE(bench.Frames(6));
    REQUIRE(focus(0, true));
    REQUIRE(bench.Frames(1));
    CHECK(!takes(0) && takes(1) && !takes(2));
    REQUIRE(focus(0, false) && focus(2, true));
    REQUIRE(bench.Frames(1));
    CHECK(takes(0) && !takes(1) && !takes(2));
    REQUIRE(focus(2, false));
    REQUIRE(bench.Frames(1));
    CHECK(!takes(0) && !takes(1) && !takes(2));
    rig.players.RequestStop();
    REQUIRE(bench.Frames(3));

    rig.play.routeGamepadToSecondPlayer = false;
    REQUIRE(rig.Start(3, &bench.windows, true));
    REQUIRE(bench.Frames(6));
    REQUIRE(focus(1, true));
    REQUIRE(bench.Frames(1));
    CHECK(!takes(0) && takes(1) && !takes(2));
}

} // namespace tryout_players_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
