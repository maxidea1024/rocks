#include "FixedTextShaper.h"
#include "IdleViewportHost.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/TextInputService.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiWorld/GameInputFilter.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>
#include <UiWorld/ViewportWorldInput.h>

// 게임 화면의 텍스트 입력 문맥 시험이다(Docs/Design/UiToolkit 53.18절). IME 기록 마커가 플레이어,
// 초점, 입력 모드와 상관없이 편집 칸의 문맥으로 가고 게임으로 새지 않는지 본다. OS IME 대신
// 마커마다 정한 글자를 확정하는 서비스를 쓴다.

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

namespace rocks::ui_world_game_text_input_tests_file {
namespace {

constexpr uint32 ViewportWidth = 200;
constexpr uint32 ViewportHeight = 100;
constexpr float EditorFontSize = 12.0f;
// 마커 하나가 확정하는 글자다.
constexpr char16_t CommittedCharacter = u'k';

const EngineSubsystemType EngineSubsystems[] = {
    MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi")};
const LocalPlayerSubsystemType PlayerSubsystems[] = {
    MakeSubsystemType<LocalPlayerSubsystem, PlayerScreenUi>("PlayerScreenUi")};

// 마커를 받을 때마다 활성 문맥에 글자 하나를 조합해 확정하는 서비스다.
class CommittingTextInput final : public ui::TextInputService {
public:
    void Activate(ui::TextInputContext& context) noexcept override {
        active = &context;
        ++activations;
    }

    void Deactivate(ui::TextInputContext& context) noexcept override {
        if (active == &context) {
            active = nullptr;
            ++deactivations;
        }
    }

    void CancelComposition(ui::TextInputContext&) noexcept override {
    }

    void NotifyLayoutChanged(ui::TextInputContext&) noexcept override {
    }

    void Process(uint32 record) noexcept override {
        ++processed;
        lastRecord = record;
        if (active == nullptr) {
            return;
        }

        ui::TextInputContext& context = *active;
        uint32 begin = 0;
        uint32 length = 0;
        context.GetSelection(begin, length);
        context.BeginComposition();
        context.SetText(begin, length, Span<const char16_t>(&CommittedCharacter, 1));
        context.UpdateCompositionRange(begin, 1);
        context.EndComposition();
    }

    ui::TextInputContext* active = nullptr;
    uint32 activations = 0;
    uint32 deactivations = 0;
    uint32 processed = 0;
    uint32 lastRecord = 0;
};

// focus를 쥐고 받은 키 사건을 모두 처리했다고 답하는 월드 위젯 창구다.
class GreedyWorldInput final : public ViewportWorldInput {
public:
    Result<bool> RoutePointer(uint32, uint32, const ui::PointerEvent&) noexcept override {
        return Result<bool>::Success(false);
    }

    bool HasPointerCapture(uint32, uint32, ui::PointerSource, uint32) noexcept override {
        return false;
    }

    void LeavePointer(uint32, ui::PointerSource, uint32) noexcept override {
    }

    void LeavePointers(uint32) noexcept override {
    }

    Result<bool> RouteKey(uint32, uint32, const input::InputEvent&) noexcept override {
        ++keys;
        return Result<bool>::Success(true);
    }

    Result<void> NoteGamepad(uint32, uint32, const input::InputEvent&) noexcept override {
        return Result<void>::Success();
    }

    bool HasFocus(uint32) const noexcept override {
        return true;
    }

    void ClearFocus(uint32, uint32) noexcept override {
    }

    void ReleasePlayers() noexcept override {
    }

    void OnViewportDestroyed() noexcept override {
    }

    uint32 keys = 0;
};

// 엔진, 플레이어 하나, 게임 화면과 화면 전체 layer의 편집 칸이다.
struct TextInputBench {
    TextInputBench() noexcept : viewport(allocator, host), toGame(allocator) {
        game.localPlayerSubsystems = PlayerSubsystems;
        game.defaultMap.name = "Hud";
        config.modules = &test::ProcessModules();
        config.subsystems = EngineSubsystems;
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
    }

    ~TextInputBench() {
        if (editor && viewport.FullScreenLayer()) {
            (void)viewport.FullScreenLayer()->RemoveChild(*editor);
        }

        if (engine) {
            if (auto* subsystem = engine->GetSubsystem<GameViewportUiSubsystem>()) {
                subsystem->Detach();
            }

            CHECK(engine->Shutdown());
        }

        engine.Reset();
        client.Reset();
    }

    bool Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        auto madeService = SharedPtr<CommittingTextInput>::TryMake(allocator);
        auto madeShaper = SharedPtr<ui::FixedTextShaper>::TryMake(allocator, allocator);
        if (!madeClient || !madeEngine || !madeService || !madeShaper) {
            return false;
        }

        client = Move(madeClient.Value());
        engine = Move(madeEngine.Value());
        service = madeService.Value();
        config.client = client.Get();
        if (!engine->Initialize(config) || !viewport.Create() ||
            !viewport.Resize(ViewportWidth, ViewportHeight, 1.0f) ||
            !engine->GetSubsystem<GameViewportUiSubsystem>()->Attach(viewport) ||
            !viewport.App().SetTextInputService(service)) {
            return false;
        }

        player = Player(0);
        auto made = SharedPtr<ui::EditableText>::TryMake(allocator, allocator, madeShaper.Value(),
                                                         ui::Platform{}, false);
        if (player.IsNull() || !made || !made.Value()->Initialize("", EditorFontSize)) {
            return false;
        }

        editor = made.Value();
        ui::CanvasSlot slot;
        slot.offset =
            Vec4(0.0f, 0.0f, static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
        const Vec2 size(static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
        return viewport.FullScreenLayer()->TryAddSlot(editor, slot).IsOk() &&
               viewport.App().UpdatePaintCache(ui::Geometry::Root(size, {}), 1.0f).IsOk() &&
               SetMode(player, InputModeGameAndUi{});
    }

    ObjectHandle Player(uint32 index) noexcept {
        auto found = client->WithInstance(
            [index](GameInstance& instance) noexcept { return instance.LocalPlayerAt(index); });
        return found ? found.Value() : ObjectHandle{};
    }

    template <class Mode>
    bool SetMode(ObjectHandle target, const Mode& mode) noexcept {
        return client
            ->WithInstance([&](GameInstance& instance) noexcept {
                return instance.WithLocalPlayer(target, [&](LocalPlayer& local) noexcept {
                    return local.GetSubsystem<PlayerScreenUi>()->SetInputMode(mode);
                });
            })
            .IsOk();
    }

    // 첫 플레이어의 초점을 편집 칸에 준다.
    bool FocusEditor() noexcept {
        auto user = viewport.PlayerUser(player);
        return user && viewport.App().SetFocus(user.Value(), editor) &&
               service->active == editor.Get();
    }

    bool Filter(Span<const input::InputEvent> events) noexcept {
        toGame.Clear();
        return filter.Filter(*client, viewport, events, toGame).IsOk();
    }

    SystemAllocator allocator;
    IdleViewportHost host;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    SharedPtr<CommittingTextInput> service;
    GameViewportUi viewport;
    SharedPtr<ui::EditableText> editor;
    ObjectHandle player;
    GameInputFilter filter;
    Array<input::InputEvent> toGame;
};

} // namespace

// 게임 화면의 편집 칸도 창의 서비스를 찾아 초점을 받으면 켜고 잃으면 끈다.
TEST(UiWorld_GameTextInputFollowsEditorFocus) {
    TextInputBench bench;
    REQUIRE(bench.Start());
    CHECK(bench.service->activations == 0);
    REQUIRE(bench.FocusEditor());
    CHECK(bench.service->activations == 1 && bench.service->deactivations == 0);
    // GameOnly는 UI 초점을 놓는다.
    REQUIRE(bench.SetMode(bench.player, InputModeGameOnly{}));
    CHECK(bench.service->active == nullptr && bench.service->deactivations == 1);
}

// 확정은 뒤따르는 키보다 먼저 들어가고, 마커는 게임에 가지 않는다. Left가 먼저면 caret은 글자
// 뒤에 남는다.
TEST(UiWorld_GameTextInputKeepsOrderWithKeys) {
    TextInputBench bench;
    REQUIRE(bench.Start());
    REQUIRE(bench.FocusEditor());
    const input::InputEvent events[] = {input::InputEvent::TextInputMethod(1),
                                        input::InputEvent::KeyDown(input::Key::Left)};
    REQUIRE(bench.Filter(events));
    CHECK(bench.editor->GetText() == "k");
    uint32 begin = 0;
    uint32 length = 0;
    bench.editor->GetSelection(begin, length);
    CHECK(begin == 0 && length == 0);
    CHECK(bench.service->processed == 1);
    CHECK(bench.toGame.Size() == 0);
}

// 초점이 없거나 capture 중이거나 월드 위젯이 focus를 쥐었거나 입력을 무시하는 중에도 마커는
// 서비스에 한 번만 간다. RouteInput을 바로 부르는 호스트도 같다.
TEST(UiWorld_GameTextInputIgnoresRoutingState) {
    TextInputBench bench;
    REQUIRE(bench.Start());
    GreedyWorldInput world;
    REQUIRE(bench.viewport.SetWorldInput(&world));
    const input::InputEvent first = input::InputEvent::TextInputMethod(1);
    REQUIRE(bench.Filter(Span<const input::InputEvent>(&first, 1)));
    CHECK(bench.service->processed == 1 && bench.service->lastRecord == 1);

    REQUIRE(bench.SetMode(bench.player, InputModeGameOnly{}));
    CHECK(bench.viewport.IsCaptured());
    const input::InputEvent second = input::InputEvent::TextInputMethod(2);
    REQUIRE(bench.Filter(Span<const input::InputEvent>(&second, 1)));
    CHECK(bench.service->processed == 2 && bench.service->lastRecord == 2);
    CHECK(bench.toGame.Size() == 0);

    ViewportInputState ignoring = bench.viewport.InputState();
    ignoring.ignoreInput = true;
    bench.viewport.SetInputState(ignoring, true);
    auto routed = bench.viewport.RouteInput(bench.player, input::InputEvent::TextInputMethod(3));
    REQUIRE(routed);
    CHECK(routed.Value() == InputRoute::ToUi);
    // 플레이어를 모르는 호출도 기록을 잃지 않는다.
    routed = bench.viewport.RouteInput(ObjectHandle{}, input::InputEvent::TextInputMethod(4));
    REQUIRE(routed);
    CHECK(routed.Value() == InputRoute::ToUi);
    CHECK(bench.service->processed == 4 && bench.service->lastRecord == 4);
    CHECK(world.keys == 0);
    REQUIRE(bench.viewport.SetWorldInput(nullptr));
}

// 확정을 받은 처리기가 플레이어를 지우면 뒤 사건은 다시 모은 플레이어로 간다.
TEST(UiWorld_GameTextInputCommitMayRemoveThePlayer) {
    TextInputBench bench;
    REQUIRE(bench.Start());
    auto second = bench.client->WithInstance(
        [](GameInstance& instance) noexcept { return instance.CreateLocalPlayer(1); });
    REQUIRE(second);
    REQUIRE(bench.SetMode(second.Value(), InputModeGameAndUi{}));
    REQUIRE(bench.FocusEditor());
    bool removed = false;
    bench.editor->SetOnTextChanged(
        Delegate<void(StringView)>::CreateLambda([&bench, &removed](StringView) noexcept {
            const ObjectHandle player = bench.player;
            removed = bench.client
                          ->WithInstance([player](GameInstance& instance) noexcept {
                              return instance.RemoveLocalPlayer(player);
                          })
                          .IsOk();
        }));
    const input::InputEvent events[] = {input::InputEvent::TextInputMethod(1),
                                        input::InputEvent::KeyDown(input::Key::W)};
    REQUIRE(bench.Filter(events));
    CHECK(removed);
    CHECK(bench.Player(0) == second.Value());
    // 키보드는 이제 남은 플레이어의 것이고, 그 UI가 받지 않아 게임에 간다.
    REQUIRE(bench.toGame.Size() == 1);
    CHECK(bench.toGame[0].type == input::InputEventType::KeyDown);
    bench.editor->SetOnTextChanged({});
}

// 자리를 잡지 못해 버린 프레임에서도 확정은 들어간다. 가장 큰 마커 하나가 앞 기록까지 맡는다.
TEST(UiWorld_GameTextInputSurvivesDroppedFrame) {
    TextInputBench bench;
    REQUIRE(bench.Start());
    REQUIRE(bench.FocusEditor());
    test::NFailAllocator failing(bench.allocator);
    Array<input::InputEvent> toGame(failing);
    const input::InputEvent events[] = {input::InputEvent::TextInputMethod(3),
                                        input::InputEvent::KeyDown(input::Key::A),
                                        input::InputEvent::TextInputMethod(7)};
    failing.FailFromAttempt(1);
    auto filtered = bench.filter.Filter(*bench.client, bench.viewport, events, toGame);
    failing.DisableFailure();
    CHECK(!filtered && filtered.Error() == ErrorCode::OutOfMemory);
    CHECK(toGame.Size() == 0);
    CHECK(bench.service->processed == 1 && bench.service->lastRecord == 7);
    CHECK(bench.editor->GetText() == "k");
}

} // namespace rocks::ui_world_game_text_input_tests_file
