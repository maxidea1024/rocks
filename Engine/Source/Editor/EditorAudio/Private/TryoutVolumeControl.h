#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class Slider;

} // namespace rocks::ui

namespace rocks::editor {

class TryoutAudio;

// 음량과 음소거에 맞는 스피커 아이콘이다(UE SVolumeControl::GetSpeakerImage의 경계).
ui::VectorImageKey TryoutVolumeIcon(float volume, bool muted) noexcept;

// 도는 Tryout의 음량을 바꾸는 줄이다(Docs/Design/AudioSystem 3.60c.3절 — UE SVolumeControl):
// 스피커 단추(음소거)와 슬라이더. 음소거한 동안 슬라이더는 0에 있고, 0보다 크게 옮기면 음소거가
// 풀린다. 도는 세션이 없으면 꺼져 있다.
//
// 사용 예(메뉴 묶음):
//   auto control = SharedPtr<TryoutVolumeControl>::TryMake(allocator, allocator, tryout);
//   (void)control.Value()->Initialize();
//   menu.AddWidget(label, control.Value());
//
// 수명: tryout과 allocator는 요소보다 오래 산다. UI 스레드 전용이다.
class TryoutVolumeControl final : public ui::Frame {
    ROCKS_UI_ELEMENT(TryoutVolumeControl, Frame)

public:
    TryoutVolumeControl(Allocator& allocator, TryoutAudio& tryout) noexcept;

    // 단추와 슬라이더를 만든다. 한 번만 부른다. 오류: 두 번째 AlreadyExists, 할당 오류.
    Result<void> Initialize() noexcept;

    // 음소거를 뒤집는다(스피커 단추).
    void ToggleMute() noexcept;
    // 슬라이더가 움직였다.
    void ChangeVolume(float volume) noexcept;

    // 슬라이더다(시험 — Initialize 전이면 null).
    ui::Slider* VolumeSlider() const noexcept {
        return slider_.Get();
    }

private:
    // 아이콘과 슬라이더를 지금 값에 맞춘다.
    void Refresh() noexcept;

    Allocator& allocator_;
    TryoutAudio& tryout_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::Slider> slider_;
};

} // namespace rocks::editor
