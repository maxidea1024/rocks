#include "TryoutMouseHint.h"

#include "../Shell/ShellCommandSets.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Easing.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/KeyChord.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/TextLabel.h>

// 게임 화면 위의 마우스 안내 글이다(Docs/Design/RocksStrata 53.5b절).
namespace rocks::editor {

namespace {

constexpr TextLiteral MouseHintClickText = Loc("Tryout.MouseHint.Click", "Click for Mouse Control");
constexpr TextLiteral MouseHintReleaseText =
    Loc("Tryout.MouseHint.Release", "{Keys} for Mouse Cursor");

// 시작 테두리와 같은 시간에 나타난다(UE SLevelViewport.cpp 5007행, 5054행).
constexpr double MouseHintFadeInSeconds = 1.5;
// UE SLevelViewportPIEAnimation::MouseControlLabelFadeout이다.
constexpr double MouseHintFadeOutSeconds = 5.0;
constexpr float MouseHintEasing = 3.0f;
// UE ShowMouseCaptureLabel·BuildMouseCaptureWidget의 치수다(5114–5160행).
constexpr float MouseHintMargin = 15.0f;
constexpr float MouseHintBoxOpacity = 0.75f;
constexpr Vec2 MouseHintIconSize{16.0f, 16.0f};
constexpr float MouseHintIconAfter = 2.0f;
constexpr float MouseHintTextPadding = 2.0f;
constexpr float MouseHintLinePadding = 2.0f;
constexpr float MouseHintFontSize = 9.0f;
constexpr ui::VectorImageKey MouseHintIcon = ui::VectorImageKey::FromPath("Viewport/Cursor");
constexpr LinearColor MouseHintBoxColor{0.0f, 0.0f, 0.0f, MouseHintBoxOpacity};
constexpr LinearColor MouseHintTextColor{1.0f, 1.0f, 1.0f, 1.0f};

// 자리 열거의 한 줄은 칸 셋이다(왼쪽, 가운데, 오른쪽).
constexpr uint32 MouseHintColumns = 3;

ui::FontStyle MouseHintFont() noexcept {
    return ui::FontStyle{.typeface = ui::Typeface::Bold, .size = MouseHintFontSize};
}

ui::StackSlot MouseHintSlot(float before, float after) noexcept {
    ui::StackSlot slot = ui::Auto;
    slot.before = before;
    slot.after = after;
    slot.alignment = ui::StackAlignment::Center;
    return slot;
}

// index번째 칸(0 앞, 1 가운데, 2 끝)에 놓을 자리다. 넘치면 앞에 붙인다.
float MouseHintOffset(uint32 index, float area, float size) noexcept {
    const float space = math::Max(area - size - MouseHintMargin * 2.0f, 0.0f);
    return MouseHintMargin + space * 0.5f * static_cast<float>(index);
}

} // namespace

TryoutMouseHint::TryoutMouseHint(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator),
      fade_(Delegate<void(float)>::CreateLambda([this](float ratio) noexcept { Step(ratio); })) {
    SetVisibility(ui::Visibility::Collapsed);
}

Result<void> TryoutMouseHint::Initialize(const TryoutMouseHintArgs& args) noexcept {
    if (!args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (box_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = args;
    auto box = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!box || !row || !icon || !label) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    label.Value()->SetColor(MouseHintTextColor);
    Result<void> built = label.Value()->BindText(HintText(), args_.shaper, MouseHintFont());
    if (built) {
        built = icon.Value()->SetStyleBrush(
            ui::StyleBrush::Svg(MouseHintIcon, MouseHintIconSize, ui::ThemeSlot::White));
        icon.Value()->SetDesiredSize(MouseHintIconSize);
    }

    if (built) {
        built = row.Value()->TryAddSlot(icon.Value(), MouseHintSlot(0.0f, MouseHintIconAfter));
    }

    if (built) {
        built = row.Value()->TryAddSlot(label.Value(),
                                        MouseHintSlot(MouseHintTextPadding, MouseHintTextPadding));
    }

    // 장면 위에 뜨는 글이라 테마를 바꿔도 검은 바탕이다(UE ButtonColorAndOpacity Black).
    if (built) {
        built = box.Value()->SetStyleBrush(ui::StyleBrush::RoundedBox(
            MouseHintBoxColor, ui::ButtonCornerRadius, LinearColor{0, 0, 0, 0}, 0.0f));
    }

    if (built) {
        const Vec4 button = ui::ButtonPadding;
        built = box.Value()->SetPadding(
            {button.x, button.y + MouseHintLinePadding, button.z, button.w + MouseHintLinePadding});
    }

    if (built) {
        built = box.Value()->TryAddChild(row.Value());
    }

    if (built) {
        built = TryAddChild(box.Value());
    }

    if (!built) {
        return built;
    }

    box_ = Move(box.Value());
    label_ = Move(label.Value());
    return SetRenderOpacity(alpha_);
}

Text TryoutMouseHint::HintText() const noexcept {
    if (!captured_) {
        return Text(MouseHintClickText);
    }

    ui::KeyChord chord = PlayWorldMouseControlChord;
    if (args_.commands) {
        const ui::CommandInfo* command =
            args_.commands->Definitions().Find(PlayWorldMouseControlCommand);
        const ui::KeyChord bound =
            command != nullptr ? ui::FirstValidChord(args_.commands->Bindings().Chords(*command))
                               : ui::KeyChord{};
        // 단축키를 지웠으면 기본 단축키를 보인다(UE GetMouseCaptureLabelText).
        if (bound.IsValid()) {
            chord = bound;
        }
    }

    auto keys = ui::KeyChordText(chord);
    return Text::Format(MouseHintReleaseText, {{"Keys", keys ? Move(keys.Value()) : Text()}});
}

void TryoutMouseHint::Sync(bool playerCursorHidden, bool mouseCaptured) noexcept {
    if (!box_) {
        return;
    }

    playerCursorHidden_ = playerCursorHidden;
    if (captured_ != mouseCaptured) {
        captured_ = mouseCaptured;
        UpdateText();
        // 게임이 마우스를 놓으면 다시 잡는 방법을 알린다. 나타나는 중이면 곧 이어서 사라진다.
        if (!captured_ && !fadingIn_ && !startPending_) {
            Play(MouseHintFadeOutSeconds, false);
        }
    }

    if (startPending_ && ui::Application::Find(*this) != nullptr) {
        startPending_ = false;
        Play(MouseHintFadeInSeconds, true);
    }

    UpdateVisibility();
}

void TryoutMouseHint::Play(double seconds, bool fadingIn) noexcept {
    if (auto played = fade_.Play(*this, seconds); !played) {
        // 탭 뒤에 숨은 화면은 보일 것이 없다.
        fade_.Stop();
        fadingIn_ = false;
        SetAlpha(0.0f);
        if (played.Error() != ErrorCode::NotReady && !reported_) {
            reported_ = true;
            Log::Warning(LogEditorFramework,
                         "The Tryout mouse hint could not be animated ({Error}); it stays hidden",
                         ErrorCodeName(played.Error()));
        }

        return;
    }

    fadingIn_ = fadingIn;
    SetAlpha(fadingIn ? 0.0f : 1.0f);
}

void TryoutMouseHint::Step(float ratio) noexcept {
    if (!fadingIn_) {
        SetAlpha(1.0f - math::EaseInOutAlpha(ratio, MouseHintEasing));
        return;
    }

    if (ratio < 1.0f) {
        SetAlpha(math::EaseOutAlpha(ratio, MouseHintEasing));
        return;
    }

    Play(MouseHintFadeOutSeconds, false);
}

void TryoutMouseHint::SetAlpha(float alpha) noexcept {
    alpha_ = math::Clamp(alpha, 0.0f, 1.0f);
    (void)SetRenderOpacity(alpha_);
    UpdateVisibility();
}

void TryoutMouseHint::UpdateVisibility() noexcept {
    // 나타나기 시작할 때(진하기 0)도 배치해 둔다.
    const bool shown = playerCursorHidden_ && (alpha_ > 0.0f || fade_.IsPlaying());
    SetVisibility(shown ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
}

void TryoutMouseHint::UpdateText() noexcept {
    if (auto bound = label_->BindText(HintText(), args_.shaper, MouseHintFont()); !bound) {
        Log::Warning(LogEditorFramework, "The Tryout mouse hint text could not be shaped ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

Vec2 TryoutMouseHint::ComputeDesiredSize(float) const noexcept {
    // 받은 자리 안에 상자를 놓는다. 자리를 요구하지 않는다.
    return {};
}

Result<void> TryoutMouseHint::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!box_) {
        return Result<void>::Success();
    }

    const Vec2 size = box_->GetDesiredSize();
    const uint32 position = static_cast<uint32>(args_.position);
    const Vec2 offset(MouseHintOffset(position % MouseHintColumns, geometry.size.x, size.x),
                      MouseHintOffset(position / MouseHintColumns, geometry.size.y, size.y));
    return box_->ArrangeIfNeeded(
        geometry.MakeChild(size, {1, 0, 0, 1, offset.x, offset.y}, {}, {}));
}

} // namespace rocks::editor
