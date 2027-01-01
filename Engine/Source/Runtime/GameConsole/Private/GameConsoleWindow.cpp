#include "GameConsoleWindow.h"

#include "GameConsoleHandle.h"
#include "GameConsoleLog.h"
#include "GameConsoleRoot.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <ConsoleUi/OutputLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <GameConsole/GameConsoleSettings.generated.h>
#include <GameConsole/GameConsoleSettings.h>
#include <Platform/File.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/ScaleLayer.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiWorld/GameViewportUi.h>

namespace rocks::detail {

namespace {

constexpr StringView HeightTarget = "Game.GameConsole.heightRatio";
// 바탕의 불투명도다. 뒤의 게임이 조금 비치지만 글자는 읽힌다.
constexpr float BackgroundOpacity = 0.96f;

} // namespace

GameConsoleWindow::GameConsoleWindow(Allocator& allocator, GameViewportUi& viewport,
                                     const GameConsoleDesc& desc) noexcept
    : allocator_(allocator), viewport_(viewport), settings_(*desc.settings), sink_(desc.log),
      shaper_(desc.shaper), platform_(desc.platform), keys_(allocator),
      session_(allocator, desc.settings, {}) {
    if (!desc.historyDirectory.IsEmpty()) {
        session_.EnableHistoryFile(desc.historyDirectory);
    }

    Update();
}

GameConsoleWindow::~GameConsoleWindow() noexcept {
    Hide();
    if (saveStep_ == SaveStep::Written) {
        SaveHeight();
    }

    if (!root_) {
        return;
    }

    // viewport가 요소를 늦게 놓아도 이 객체를 부르지 않는다.
    root_->SetOnEscape({});
    if (viewport_.OverlayLayer()) {
        (void)viewport_.OverlayLayer()->RemoveChild(*root_);
    }
}

GameConsoleRoot* GameConsoleWindow::Root() const noexcept {
    return root_.Get();
}

GameConsoleHandle* GameConsoleWindow::Handle() const noexcept {
    return handle_.Get();
}

ui::OutputLog* GameConsoleWindow::LogView() const noexcept {
    return log_.Get();
}

ui::ScaleLayer* GameConsoleWindow::ScaleRoot() const noexcept {
    return scale_.Get();
}

ui::EditableText& GameConsoleWindow::InputEditor() const noexcept {
    return log_->Input()->Box()->Editor();
}

const GameConsoleSettings* GameConsoleWindow::Settings() const noexcept {
    return static_cast<const GameConsoleSettings*>(
        settings_.FindSettings(GeneratedType<GameConsoleSettings>::Id()));
}

bool GameConsoleWindow::IsToggleKey(input::Key key) const noexcept {
    return keys_.Contains(key);
}

Result<SharedPtr<ui::OutputLog>> GameConsoleWindow::MakeLog() noexcept {
    using LogResult = Result<SharedPtr<ui::OutputLog>>;
    auto log = SharedPtr<ui::OutputLog>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!log) {
        return LogResult::Failure(log.Error());
    }

    auto built = log.Value()->Initialize(
        {.sink = sink_,
         .onCommand =
             Delegate<void(StringView)>::CreateRaw(&session_, &ui::ConsoleSession::Execute),
         .onSuggestions = ui::SuggestionTextBox::SuggestionFactory::CreateRaw(
             &session_, &ui::ConsoleSession::Suggest),
         .onHistory = ui::SuggestionTextBox::HistoryFactory::CreateRaw(
             &session_, &ui::ConsoleSession::ListHistory),
         .suggestionPlacement = ui::MenuPlacement::Above});
    if (!built) {
        return LogResult::Failure(built.Error());
    }

    // 로그를 눌렀다 돌아와도 적던 줄을 모두 고르지 않는다. 고르면 다음 글자가 줄을 지운다.
    log.Value()->Input()->Box()->SetSelectAllTextWhenFocused(false);
    return LogResult::Success(log.Value());
}

Result<SharedPtr<ui::Element>>
GameConsoleWindow::MakePanel(const SharedPtr<ui::OutputLog>& log) noexcept {
    using PanelResult = Result<SharedPtr<ui::Element>>;
    auto panel = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto handle = SharedPtr<GameConsoleHandle>::TryMake(allocator_, allocator_);
    if (!panel || !column || !handle) {
        return PanelResult::Failure(ErrorCode::OutOfMemory);
    }

    panel.Value()->SetColor(LinearColor{1.0f, 1.0f, 1.0f, BackgroundOpacity});
    auto built = panel.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Background));
    if (built) {
        built = handle.Value()->Initialize(
            Delegate<void(Vec2)>::CreateLambda([this](Vec2 bottom) noexcept {
                if (root_) {
                    root_->SetBottomAt(bottom);
                }
            }),
            Delegate<void()>::CreateLambda([this]() noexcept { saveStep_ = SaveStep::Changed; }));
    }

    if (built) {
        built = column.Value()->TryAddSlot(log, {.rule = ui::StackSizeRule::Fill});
    }

    if (built) {
        built = column.Value()->TryAddSlot(handle.Value(), {});
    }

    if (built) {
        built = panel.Value()->TryAddChild(column.Value());
    }

    if (!built) {
        return PanelResult::Failure(built.Error());
    }

    handle_ = handle.Value();
    return PanelResult::Success(panel.Value());
}

Result<void> GameConsoleWindow::Build() noexcept {
    auto log = MakeLog();
    if (!log) {
        return Result<void>::Failure(log.Error());
    }

    auto panel = MakePanel(log.Value());
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    auto root = SharedPtr<GameConsoleRoot>::TryMake(allocator_, allocator_);
    auto scale = SharedPtr<ui::ScaleLayer>::TryMake(allocator_, allocator_);
    if (!root || !scale) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto built = scale.Value()->TryAddChild(panel.Value());
    if (built) {
        built = root.Value()->TryAddChild(scale.Value());
    }

    if (built) {
        root.Value()->SetVisibility(ui::Visibility::Collapsed);
        ui::CanvasSlot full;
        full.anchorMax = Vec2(1.0f, 1.0f);
        full.offset = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
        built = viewport_.OverlayLayer()->TryAddSlot(root.Value(), full);
    }

    if (!built) {
        return built;
    }

    root.Value()->SetOnEscape(Delegate<void()>::CreateRaw(this, &GameConsoleWindow::HandleEscape));
    log_ = log.Value();
    root_ = root.Value();
    scale_ = scale.Value();
    return Result<void>::Success();
}

Result<void> GameConsoleWindow::Show() noexcept {
    if (shown_) {
        return Result<void>::Success();
    }

    if (!root_) {
        if (auto built = Build(); !built) {
            handle_ = {};
            return built;
        }
    }

    ReadHeight();
    UpdateScale();
    root_->SetVisibility(ui::Visibility::Visible);
    ui::EditableText& editor = InputEditor();
    auto begun = viewport_.BeginOverlayInput(root_, editor.Parent()->FindChild(&editor));
    if (!begun) {
        root_->SetVisibility(ui::Visibility::Collapsed);
        return begun;
    }

    shown_ = true;
    log_->Refresh();
    if (!textInputChecked_) {
        textInputChecked_ = true;
        const ui::UiHostServices* const host = root_->FindUiHostServices();
        if (host == nullptr || !host->TextInput()) {
            Log::Warning(LogGameConsole,
                         "The game window has no text input service; the console takes characters "
                         "without an input method");
        }
    }

    return Result<void>::Success();
}

void GameConsoleWindow::Hide() noexcept {
    if (!shown_) {
        return;
    }

    // 숨기기 전에 포커스를 비운다. 조합하던 글자가 확정되어 입력 줄에 남는다.
    shown_ = false;
    viewport_.EndOverlayInput();
    root_->SetVisibility(ui::Visibility::Collapsed);
}

void GameConsoleWindow::HandleEscape() noexcept {
    ui::SuggestionTextBox& input = *log_->Input();
    if (input.GetText().IsEmpty()) {
        Hide();
        return;
    }

    if (auto cleared = input.SetText(""); !cleared) {
        Log::Warning(LogGameConsole, "The console line could not be cleared: {Error}",
                     ErrorCodeName(cleared.Error()));
    }
}

void GameConsoleWindow::Update() noexcept {
    if (const GameConsoleSettings* const settings = Settings(); settings != nullptr) {
        auto read = keys_.Read(settings->keys);
        if (!read && !keysWarned_) {
            keysWarned_ = true;
            Log::Warning(LogGameConsole, "The console keys could not be read: {Error}",
                         ErrorCodeName(read.Error()));
        }
    } else {
        // 설정을 등록하지 않은 호스트다. 기본 키로 연다.
        (void)keys_.Read(Array<String>(allocator_));
    }

    SaveHeight();
    // viewport가 층을 스스로 닫았다(요소가 떨어짐).
    if (shown_ && !viewport_.HasOverlayInput()) {
        shown_ = false;
        root_->SetVisibility(ui::Visibility::Collapsed);
    }

    if (shown_) {
        ReadHeight();
        UpdateScale();
    }
}

void GameConsoleWindow::UpdateScale() noexcept {
    const float scale = viewport_.Scale();
    const float wanted = scale > 0.0f ? math::Max(1.0f, 1.0f / scale) : 1.0f;
    if (auto set = scale_->SetScale(wanted); !set) {
        Log::Warning(LogGameConsole, "The console could not use the scale {Scale}: {Error}", wanted,
                     ErrorCodeName(set.Error()));
    }
}

void GameConsoleWindow::ReadHeight() noexcept {
    const GameConsoleSettings* const settings = Settings();
    if (settings != nullptr && saveStep_ == SaveStep::Clean && !handle_->IsDragging()) {
        root_->SetHeightRatio(settings->heightRatio);
    }
}

Result<void> GameConsoleWindow::WriteHeight() noexcept {
    if (saveStep_ == SaveStep::Written) {
        auto saved = config::SaveUserConfig(settings_, platform::PhysicalFileSystem());
        // 사용자 폴더가 없는 실행이다(시험, 봉인 모드). 저장할 곳이 없는 것은 실패가 아니다.
        return saved || saved.Error() == ErrorCode::Unsupported
                   ? Result<void>::Success()
                   : Result<void>::Failure(saved.Error());
    }

    StringBuilder<> text(allocator_);
    if (auto built = text.TryAppendFormat("{}", root_->HeightRatio()); !built) {
        return built;
    }

    return config::SetUserValue(settings_, HeightTarget, text.View());
}

void GameConsoleWindow::SaveHeight() noexcept {
    if (saveStep_ == SaveStep::Clean || Settings() == nullptr) {
        return;
    }

    const auto written = WriteHeight();
    saveStep_ = written && saveStep_ == SaveStep::Changed ? SaveStep::Written : SaveStep::Clean;
    if (!written && !saveWarned_) {
        saveWarned_ = true;
        Log::Warning(LogGameConsole, "The height of the console was not saved: {Error}",
                     ErrorCodeName(written.Error()));
    }
}

} // namespace rocks::detail
