#pragma once

#include "FixedTextShaper.h"
#include "RecordingViewportHost.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <TestSupport/Test.h>
#include <UiCore/TextInputService.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiWorld/GameInputFilter.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>

// 편집 칸이 있는 게임 화면 시험의 공용 지지대다(GameTextInputTests·GameOverlayInputTests).

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

namespace rocks::text_input_bench {

inline constexpr uint32 ViewportWidth = 200;
inline constexpr uint32 ViewportHeight = 100;
inline constexpr float EditorFontSize = 12.0f;
// 마커 하나가 확정하는 글자다.
inline constexpr char16_t CommittedCharacter = u'k';

inline const EngineSubsystemType EngineSubsystems[] = {
    MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi")};
inline const LocalPlayerSubsystemType PlayerSubsystems[] = {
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
        // 실제 창처럼 caret을 넣은 글자 뒤에 둔다.
        context.SetSelection(begin + 1, 0);
        context.EndComposition();
    }

    ui::TextInputContext* active = nullptr;
    uint32 activations = 0;
    uint32 deactivations = 0;
    uint32 processed = 0;
    uint32 lastRecord = 0;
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
        for (const auto& added : {editor, secondEditor}) {
            if (added && viewport.FullScreenLayer()) {
                (void)viewport.FullScreenLayer()->RemoveChild(*added);
            }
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
        shaper = madeShaper.Value();
        editor = AddEditor("");
        return !player.IsNull() && editor && SetMode(player, InputModeGameAndUi{});
    }

    // 화면 전체 layer에 편집 칸을 더한다. 실패하면 비어 있다.
    SharedPtr<ui::EditableText> AddEditor(StringView text) noexcept {
        auto made = SharedPtr<ui::EditableText>::TryMake(allocator, allocator, shaper,
                                                         ui::Platform{}, false);
        if (!made || !made.Value()->Initialize(text, EditorFontSize)) {
            return {};
        }

        ui::CanvasSlot slot;
        slot.alignment = {};
        slot.offset =
            Vec4(0.0f, 0.0f, static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
        const Vec2 size(static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
        if (!viewport.FullScreenLayer()->TryAddSlot(made.Value(), slot) ||
            !viewport.App().UpdatePaintCache(ui::Geometry::Root(size, {}), 1.0f)) {
            return {};
        }

        return made.Value();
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
        return Focus(player, editor);
    }

    bool Focus(ObjectHandle target, const SharedPtr<ui::EditableText>& wanted) noexcept {
        auto user = viewport.PlayerUser(target);
        return user && viewport.App().SetFocus(user.Value(), wanted) &&
               service->active == wanted.Get();
    }

    bool Filter(Span<const input::InputEvent> events) noexcept {
        toGame.Clear();
        return filter.Filter(*client, viewport, events, toGame).IsOk();
    }

    SystemAllocator allocator;
    RecordingViewportHost host;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    SharedPtr<CommittingTextInput> service;
    GameViewportUi viewport;
    SharedPtr<ui::FixedTextShaper> shaper;
    SharedPtr<ui::EditableText> editor;
    // 둘째 플레이어의 칸이다(그 플레이어를 쓰는 시험만 만든다).
    SharedPtr<ui::EditableText> secondEditor;
    ObjectHandle player;
    GameInputFilter filter;
    Array<input::InputEvent> toGame;
};

} // namespace rocks::text_input_bench
