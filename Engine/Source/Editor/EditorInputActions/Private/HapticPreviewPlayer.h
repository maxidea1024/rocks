#pragma once

#include "InputGamepadLink.h"

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <InputActions/Haptics/HapticEffect.h>
#include <InputActions/Haptics/HapticPlayer.h>

namespace rocks::editor {

// 에디터에서 진동 효과 하나를 패드로 들려 준다(Docs/Design/InputActions 9.8절 — UE
// FAssetTypeActions_ForceFeedbackEffect의 재생). 한 번에 하나만 재생한다. 재생하는 동안만 패드를
// 열고, 시작할 때 처음으로 연결되어 있던 패드 하나에만 쓴다. 끝나거나 멈추면 모터를 0으로 두고
// 닫는다. 게임 스레드 전용이다.
//
// 사용 예:
//   HapticPreviewPlayer preview(allocator, link);
//   if (auto playing = preview.Play(effect); !playing) {
//       ... // NotFound면 패드를 연결하라고 알린다
//   }
//   preview.Update(seconds);   // 프레임마다
class HapticPreviewPlayer final {
public:
    HapticPreviewPlayer(Allocator& allocator, SharedPtr<InputGamepadLink> link) noexcept;
    ~HapticPreviewPlayer() noexcept;

    HapticPreviewPlayer(const HapticPreviewPlayer&) = delete;
    HapticPreviewPlayer& operator=(const HapticPreviewPlayer&) = delete;

    // effect의 지금 값을 처음부터 재생한다. 재생하던 것은 먼저 멈춘다. 재생하는 사본을 두므로 뒤에
    // 고친 값은 다음 재생에 쓰인다. 오류(아무것도 재생하지 않는다): 연결된 패드가 없음 NotFound,
    // 패드나 진동이 없는 플랫폼 Unsupported·DependencyFailed, id가 0이거나 평탄화하지 않은 커브
    // slot이 있음 InvalidArgument, 할당 실패 OutOfMemory, 장치의 오류.
    Result<void> Play(const input::HapticEffect& effect) noexcept;
    // 모터를 0으로 두고 끝낸다. 재생하지 않으면 아무 일도 없다.
    void Stop() noexcept;

    // 실제로 흐른 초만큼 나아가 모터에 쓴다. 효과가 끝나거나 패드가 끊기면 멈춘다. 음수나 비유한
    // 값은 0으로 본다.
    void Update(double seconds) noexcept;

    bool IsPlaying() const noexcept {
        return playing_ != Guid{};
    }

    // 재생하는 효과의 id다. 재생하지 않으면 0이다.
    const Guid& PlayingEffect() const noexcept {
        return playing_;
    }

private:
    // 연 패드에서 재생할 하나를 고르고 모터를 쓸 수 있는지 본다.
    Result<void> ChooseGamepad() noexcept;

    SharedPtr<InputGamepadLink> link_;
    input::HapticPlayer player_;
    Guid playing_{};
    uint32 gamepad_ = 0;
};

} // namespace rocks::editor
