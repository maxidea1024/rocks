#include "HapticPreviewPlayer.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Input/InputState.h>
#include <Input/InputTypes.h>
#include <Input/MotorValues.h>

namespace rocks::editor {

namespace haptic_preview_player_file {

namespace {

constexpr LogCategory LogHapticPreview{"EditorInputActions.HapticPreview"};

void WarnHapticPreview(const Result<void>& written) noexcept {
    if (!written) {
        Log::Warning(LogHapticPreview, "The haptic preview could not drive the gamepad: {Error}",
                     ErrorCodeName(written.Error()));
    }
}

} // namespace

} // namespace haptic_preview_player_file

using namespace haptic_preview_player_file;

HapticPreviewPlayer::HapticPreviewPlayer(Allocator& allocator,
                                         SharedPtr<InputGamepadLink> link) noexcept
    : link_(Move(link)), player_(allocator) {
}

HapticPreviewPlayer::~HapticPreviewPlayer() noexcept {
    Stop();
}

Result<void> HapticPreviewPlayer::Play(const input::HapticEffect& effect) noexcept {
    Stop();
    if (!link_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 값이 잘못되었으면 패드를 열지 않는다.
    if (auto started = player_.PlayHapticEffect(effect, {}); !started) {
        return started;
    }

    auto ready = link_->Open();
    if (ready) {
        ready = ChooseGamepad();
        if (!ready) {
            link_->Close();
        }
    }

    if (!ready) {
        player_.StopAll();
        return ready;
    }

    playing_ = effect.id;
    return Result<void>::Success();
}

Result<void> HapticPreviewPlayer::ChooseGamepad() noexcept {
    const input::InputState& pads = link_->Poll();
    for (uint32 index = 0; index < input::MaxGamepads; ++index) {
        if (pads.IsGamepadConnected(index)) {
            gamepad_ = index;
            // 진동이 없는 backend는 여기서 드러난다. 재생하는 척하지 않는다.
            return link_->SetMotors(index, input::MotorValues());
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void HapticPreviewPlayer::Stop() noexcept {
    if (!IsPlaying()) {
        return;
    }

    playing_ = Guid{};
    player_.StopAll();
    // 끊긴 패드는 쓸 곳이 없다.
    if (auto silenced = link_->SetMotors(gamepad_, input::MotorValues());
        !silenced && silenced.Error() != ErrorCode::NotFound) {
        WarnHapticPreview(silenced);
    }

    link_->Close();
}

void HapticPreviewPlayer::Update(double seconds) noexcept {
    if (!IsPlaying()) {
        return;
    }

    if (!link_->Poll().IsGamepadConnected(gamepad_)) {
        Log::Info(LogHapticPreview, "The gamepad was disconnected; the haptic preview stops");
        Stop();
        return;
    }

    input::HapticUpdateContext context;
    context.deltaSeconds = math::IsFinite(seconds) && seconds > 0.0 ? seconds : 0.0;
    context.unscaledDeltaSeconds = context.deltaSeconds;
    const input::MotorValues motors = player_.Update(context);
    if (player_.ActiveEffectCount() == 0) {
        Stop();
        return;
    }

    if (auto written = link_->SetMotors(gamepad_, motors); !written) {
        WarnHapticPreview(written);
        Stop();
    }
}

} // namespace rocks::editor
