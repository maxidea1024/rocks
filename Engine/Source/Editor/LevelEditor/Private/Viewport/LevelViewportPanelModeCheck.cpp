#include "../LevelEditorLog.h"
#include "../Modes/LevelModeCommands.h"
#include "LevelViewportPanel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <EditorViewport/Modes/EditorModeDesc.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <EditorViewport/Modes/EditorModeToken.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 편집 모드 self-check다(Docs/Design/RocksStrata 51.9절): 시험 모드 하나를 등록해 단축키로 켜고,
// Modes 패널이 viewport 왼쪽에 열리는지, Selection으로 돌아가면 닫히는지 본다.
namespace rocks::editor {

namespace {

constexpr StringView ModeCheckId = "LevelEditorSelfCheck";
constexpr TextLiteral ModeCheckName = Invariant("Self Test");
constexpr TextLiteral ModeCheckText = Invariant("Self test mode panel");
constexpr Guid ModeCheckCommand{0x4C5645444D4F4445ull, 1};
constexpr ui::VectorImageKey ModeCheckIcon = ui::VectorImageKey::FromPath("Toolbar/Sparks");
// 다른 모듈이 등록한 모드보다 앞이다. Selection 다음 자리(Shift+2)다.
constexpr int32 ModeCheckOrder = -1000;
constexpr StringView ModeCheckCaptureFileName = "EditorModes.ppm";

// 화면 하나만 있는 모드다. 만든 화면을 밖에서 본다.
class LevelModeCheckMode final : public EditorMode {
public:
    explicit LevelModeCheckMode(WeakPtr<ui::Element>& content) noexcept : content_(content) {
    }

    Result<void> Enter(const PanelServices&) noexcept override {
        return Result<void>::Success();
    }

    void Exit() noexcept override {
    }

    bool HasPanel() const noexcept override {
        return true;
    }

    Result<SharedPtr<ui::Element>> MakePanel(const PanelContext& context) noexcept override {
        using Made = Result<SharedPtr<ui::Element>>;
        auto label = ui::MakePlainLabel(context.allocator, context.shaper, ModeCheckText,
                                        ui::NormalFontSize);
        if (!label) {
            return Made::Failure(label.Error());
        }

        const SharedPtr<ui::Element> content = label.Value();
        content_ = content;
        return Made::Success(content);
    }

private:
    WeakPtr<ui::Element>& content_;
};

} // namespace

bool LevelViewportPanel::CheckModes(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {What}", what);
            passed = false;
        }

        return condition;
    };
    if (!expect(args_.modes != nullptr && args_.modeCommands != nullptr &&
                    context.panels != nullptr,
                "the level viewport has the editor modes, their commands and the panel registry")) {
        return false;
    }

    EditorModeManager& modes = *args_.modes;
    const usize countBefore = modes.Count();
    WeakPtr<ui::Element> content;
    auto registered = modes.Register(
        {.id = ModeCheckId,
         .displayName = Text(ModeCheckName),
         .icon = ModeCheckIcon,
         .command = ModeCheckCommand,
         .order = ModeCheckOrder,
         .make = Delegate<Result<UniquePtr<EditorMode>>(Allocator&)>::CreateLambda(
             [&content](Allocator& allocator) noexcept -> Result<UniquePtr<EditorMode>> {
                 using Made = Result<UniquePtr<EditorMode>>;
                 auto made = UniquePtr<LevelModeCheckMode>::TryMake(allocator, content);
                 return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
             })});
    if (!expect(registered.IsOk() && modes.Count() == countBefore + 1,
                "the self-test editor mode is registered")) {
        return false;
    }

    const auto press = [this](input::Key digit) noexcept {
        const ui::KeyChord chord{.key = digit, .shift = true};
        const ui::KeyEvent key{.input = input::InputEvent::KeyDown(chord.key), .chord = chord};
        return OnKeyEvent(key).IsHandled();
    };
    const ui::CommandList* commands = args_.modeCommands->Commands();
    expect(commands != nullptr && commands->IsEnabled(ModeCheckCommand) &&
               !commands->IsChecked(ModeCheckCommand) && commands->IsChecked(SelectionModeCommand),
           "the new editor mode has an enabled command and Selection is the active mode");
    expect(!context.panels->IsOpen(EditorModesPanelId), "the Modes panel is closed in Selection");

    // 단축키로 켜면 viewport 왼쪽에 그 모드의 화면이 열린다.
    expect(press(input::Key::Digit2) && modes.ActiveId() == ModeCheckId,
           "Shift+2 starts the mode after Selection");
    expect(context.drawFrames.Execute() && context.panels->IsOpen(EditorModesPanelId),
           "the Modes panel opens with the mode");
    // 패널의 화면을 잡은 참조는 여기서 놓는다. 아래에서 닫힌 패널이 화면을 놓았는지 본다.
    {
        const SharedPtr<ui::Element> shown = content.Lock();
        if (expect(static_cast<bool>(shown), "the Modes panel shows the panel of the mode")) {
            const auto panel = shown->GetGeometry().WindowBounds();
            const auto viewport = viewport_->GetGeometry().WindowBounds();
            expect(panel && viewport && panel.Value().max.x > panel.Value().min.x &&
                       panel.Value().max.x <= viewport.Value().min.x,
                   "the Modes panel is left of the level viewport");
        }
    }

    if (context.capture.IsBound()) {
        expect(context.capture.Execute(ModeCheckCaptureFileName), "the editor mode is captured");
    }

    expect(press(input::Key::Digit1) && modes.ActiveId() == SelectionModeId,
           "Shift+1 returns to Selection");
    expect(context.drawFrames.Execute() && !context.panels->IsOpen(EditorModesPanelId) &&
               content.Lock() == nullptr,
           "the Modes panel closes in Selection");
    registered.Value().Reset();
    commands = args_.modeCommands->Commands();
    expect(context.drawFrames.Execute() && modes.Count() == countBefore && commands != nullptr &&
               !commands->IsEnabled(ModeCheckCommand),
           "releasing the self-test mode removes its command");
    return passed;
}

} // namespace rocks::editor
