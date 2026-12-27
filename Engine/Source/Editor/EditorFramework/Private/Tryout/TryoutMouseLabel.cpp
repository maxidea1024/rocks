#include "TryoutMouseLabel.h"

#include "../Shell/ShellCommandSets.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/KeyChord.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/TextLabel.h>

// 커서 아이콘과 마우스 안내 글이다(Docs/Design/RocksStrata 53.5b절).
namespace rocks::editor {

namespace {

constexpr TextLiteral MouseLabelClickText =
    Loc("Tryout.MouseHint.Click", "Click for Mouse Control");
constexpr TextLiteral MouseLabelReleaseText =
    Loc("Tryout.MouseHint.Release", "{Keys} for Mouse Cursor");

// UE BuildMouseCaptureWidget의 치수다(5124–5160행).
constexpr Vec2 MouseLabelIconSize{16.0f, 16.0f};
constexpr float MouseLabelIconAfter = 2.0f;
constexpr float MouseLabelTextPadding = 2.0f;
constexpr float MouseLabelFontSize = 9.0f;
constexpr ui::VectorImageKey MouseLabelIcon = ui::VectorImageKey::FromPath("Viewport/Cursor");

ui::FontStyle MouseLabelFont() noexcept {
    return ui::FontStyle{.typeface = ui::Typeface::Bold, .size = MouseLabelFontSize};
}

ui::StackSlot MouseLabelSlot(float before, float after) noexcept {
    ui::StackSlot slot = ui::Auto;
    slot.before = before;
    slot.after = after;
    slot.alignment = ui::StackAlignment::Center;
    return slot;
}

} // namespace

TryoutMouseLabel::TryoutMouseLabel(Allocator& allocator) noexcept
    : Frame(allocator), allocator_(allocator) {
}

Result<void> TryoutMouseLabel::Initialize(const TryoutMouseLabelArgs& args) noexcept {
    if (!args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (label_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = args;
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!row || !icon || !label) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    label.Value()->SetColor(args_.text);
    Result<void> built = label.Value()->BindText(CurrentText(), args_.shaper, MouseLabelFont());
    if (built) {
        built = icon.Value()->SetStyleBrush(
            ui::StyleBrush::Svg(MouseLabelIcon, MouseLabelIconSize, args_.icon));
        icon.Value()->SetDesiredSize(MouseLabelIconSize);
    }

    if (built) {
        built = row.Value()->TryAddSlot(icon.Value(), MouseLabelSlot(0.0f, MouseLabelIconAfter));
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            label.Value(), MouseLabelSlot(MouseLabelTextPadding, MouseLabelTextPadding));
    }

    // 여백용 Frame은 바탕을 그리지 않는다.
    if (built) {
        built = SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built = TryAddChild(row.Value());
    }

    if (built) {
        label_ = Move(label.Value());
    }

    return built;
}

Text TryoutMouseLabel::CurrentText() const noexcept {
    if (!captured_) {
        return Text(MouseLabelClickText);
    }

    ui::KeyChord chord = PlayWorldMouseControlChord;
    if (args_.commands) {
        const ui::CommandInfo* command =
            args_.commands->Definitions().Find(PlayWorldMouseControlCommand);
        const ui::KeyChord bound =
            command != nullptr ? ui::FirstValidChord(args_.commands->Bindings().Chords(*command))
                               : ui::KeyChord{};
        // 단축키를 지웠으면 기본 단축키를 보인다(UE GetMouseCaptureLabelText). IsValid는 빈
        // 단축키에도 참이다.
        if (bound != ui::KeyChord{}) {
            chord = bound;
        }
    }

    auto keys = ui::KeyChordText(chord);
    return Text::Format(MouseLabelReleaseText, {{"Keys", keys ? Move(keys.Value()) : Text()}});
}

bool TryoutMouseLabel::SetCaptured(bool captured) noexcept {
    if (captured_ == captured || !label_) {
        return false;
    }

    captured_ = captured;
    if (auto bound = label_->BindText(CurrentText(), args_.shaper, MouseLabelFont()); !bound) {
        Log::Warning(LogEditorFramework, "The Tryout mouse hint text could not be shaped ({Error})",
                     ErrorCodeName(bound.Error()));
    }

    return true;
}

} // namespace rocks::editor
