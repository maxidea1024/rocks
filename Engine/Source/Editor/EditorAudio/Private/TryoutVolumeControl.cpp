#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TryoutVolumeControl.h"

#include "EditorAudioLog.h"
#include "TryoutAudio.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/Slider.h>
#include <UiFramework/Layout/HorizontalStack.h>

// 도는 Tryout의 음량을 바꾸는 줄이다(Docs/Design/AudioSystem 3.60c.3절).
namespace rocks::editor {

namespace {

// UE SVolumeControl::Construct의 치수다.
constexpr Vec4 VolumePadding{2.0f, 1.0f, 2.0f, 1.0f};
constexpr float VolumeSliderBefore = 8.0f;
constexpr float VolumeSliderAfter = 1.0f;
constexpr Vec2 VolumeIconSize{16.0f, 16.0f};
// 줄의 폭이다(UE MinWidth 100 — Rocks 메뉴의 숫자 칸보다 조금 넓게 둔다).
constexpr float VolumeSliderWidth = 120.0f;
constexpr float VolumeSliderHeight = 16.0f;

void WarnVolume(ErrorCode error) noexcept {
    // NotReady는 메뉴가 열린 동안 끝난 세션이다.
    if (error != ErrorCode::NotReady) {
        Log::Warning(LogEditorAudio, "The Tryout volume could not be changed ({Error})",
                     ErrorCodeName(error));
    }
}

} // namespace

ui::VectorImageKey TryoutVolumeIcon(float volume, bool muted) noexcept {
    if (muted) {
        return ui::VectorImageKey::FromPath("AudioInspector/Mute");
    }

    if (volume > 0.67f) {
        return ui::VectorImageKey::FromPath("Audio/VolumeHigh");
    }

    if (volume > 0.33f) {
        return ui::VectorImageKey::FromPath("Audio/VolumeMid");
    }

    return volume > 0.01f ? ui::VectorImageKey::FromPath("Audio/VolumeLow")
                          : ui::VectorImageKey::FromPath("Audio/VolumeOff");
}

TryoutVolumeControl::TryoutVolumeControl(Allocator& allocator, TryoutAudio& tryout) noexcept
    : Frame(allocator), allocator_(allocator), tryout_(tryout) {
}

Result<void> TryoutVolumeControl::Initialize() noexcept {
    if (slider_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto slider = SharedPtr<ui::Slider>::TryMake(allocator_, allocator_);
    if (!row || !icon || !button || !slider) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    TryoutVolumeControl* self = this;
    icon.Value()->SetDesiredSize(VolumeIconSize);
    Result<void> built = button.Value()->Construct(
        {.content = icon.Value(),
         .style = ui::SimpleButtonStyle(),
         .horizontalAlignment = ui::StackAlignment::Center,
         .verticalAlignment = ui::StackAlignment::Center,
         .onClicked = Delegate<void()>::CreateLambda([self]() noexcept { self->ToggleMute(); })});
    slider.Value()->SetDesiredSize({VolumeSliderWidth, VolumeSliderHeight});
    slider.Value()->SetOnChanged(Delegate<void(float)>::CreateLambda(
        [self](float volume) noexcept { self->ChangeVolume(volume); }));
    if (built) {
        built = row.Value()->TryAddSlot(button.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(slider.Value(), {.rule = ui::StackSizeRule::Fill,
                                                         .before = VolumeSliderBefore,
                                                         .after = VolumeSliderAfter,
                                                         .alignment = ui::StackAlignment::Center});
    }

    // 여백용 Frame은 바탕을 그리지 않는다.
    if (built) {
        built = SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built = SetPadding(VolumePadding);
    }

    if (built) {
        built = TryAddChild(row.Value());
    }

    if (!built) {
        return built;
    }

    icon_ = Move(icon.Value());
    slider_ = Move(slider.Value());
    Refresh();
    return Result<void>::Success();
}

void TryoutVolumeControl::ToggleMute() noexcept {
    if (auto changed = tryout_.SetMuted(!tryout_.IsMuted()); !changed) {
        WarnVolume(changed.Error());
    }

    Refresh();
}

void TryoutVolumeControl::ChangeVolume(float volume) noexcept {
    // 0보다 크게 옮기면 음소거를 푼다(UE OnWriteValue).
    const bool muted = tryout_.IsMuted() && volume <= 0.0f;
    if (auto changed = tryout_.SetVolume(volume, muted); !changed) {
        WarnVolume(changed.Error());
    }

    Refresh();
}

void TryoutVolumeControl::Refresh() noexcept {
    // 메뉴를 연 채 세션이 끝났으면 다음 조작에서 꺼진다.
    SetEnabled(tryout_.AnyAudio() != nullptr);
    const float shown = tryout_.IsMuted() ? 0.0f : tryout_.Volume();
    if (slider_->GetValue() != shown) {
        // [0, 1] 안이라 늘 받는 값이다.
        (void)slider_->SetValue(shown);
    }

    if (auto drawn = icon_->SetStyleBrush(
            ui::StyleBrush::Svg(TryoutVolumeIcon(tryout_.Volume(), tryout_.IsMuted()),
                                VolumeIconSize, ui::ThemeSlot::Foreground));
        !drawn) {
        Log::Warning(LogEditorAudio, "The Tryout volume icon could not be changed ({Error})",
                     ErrorCodeName(drawn.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
