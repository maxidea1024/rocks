#include <Gameplay/Camera/Shakes/CameraShakeState.h>

// shake 시간·blend 상태다(Docs/Design/EngineRuntime 37.8.2절 — UE CameraShakeBase.cpp
// FCameraShakeState).
namespace rocks {

void CameraShakeState::Start(const CameraShakeInfo& info, bool overrideDuration,
                             double duration) noexcept {
    const CameraShakeState previous = *this;
    info_ = info;
    hasBlendIn_ = info_.blendIn > 0.0;
    hasBlendOut_ = info_.blendOut > 0.0;
    if (overrideDuration) {
        info_.durationType = CameraShakeDurationType::Fixed;
        info_.duration = duration;
    }

    InitializePlaying();
    if (!previous.playing_) {
        return;
    }

    // 재시작: blend out 중이었으면 빠진 만큼 blend in을 앞당기고, 앞에 blend out이 없었으면
    // blend in을 건너뛴다.
    if (hasBlendIn_ && previous.hasBlendOut_ && previous.blendingOut_) {
        blendInTime_ = info_.blendIn * (1.0 - previous.blendOutTime_ / previous.info_.blendOut);
    } else if (hasBlendIn_ && !previous.hasBlendOut_) {
        blendingIn_ = false;
    }
}

void CameraShakeState::InitializePlaying() noexcept {
    elapsed_ = 0.0;
    blendInTime_ = 0.0;
    blendOutTime_ = 0.0;
    blendingIn_ = hasBlendIn_;
    blendingOut_ = false;
    playing_ = true;
}

double CameraShakeState::Update(double deltaSeconds) noexcept {
    double weight = 1.0;
    elapsed_ += deltaSeconds;
    if (blendingIn_) {
        blendInTime_ += deltaSeconds;
    }

    if (blendingOut_) {
        blendOutTime_ += deltaSeconds;
    }

    if (info_.durationType == CameraShakeDurationType::Fixed) {
        if (elapsed_ < 0.0 || elapsed_ >= info_.duration) {
            playing_ = false;
            return 0.0;
        }

        const double remaining = info_.duration - elapsed_;
        if (hasBlendOut_ && !blendingOut_ && remaining < info_.blendOut) {
            blendingOut_ = true;
            blendOutTime_ = info_.blendOut - remaining;
        }
    }

    if (hasBlendIn_ && blendingIn_) {
        if (blendInTime_ < info_.blendIn) {
            weight *= blendInTime_ / info_.blendIn;
        } else {
            blendingIn_ = false;
            blendInTime_ = info_.blendIn;
        }
    }

    if (hasBlendOut_ && blendingOut_) {
        if (blendOutTime_ < info_.blendOut) {
            weight *= 1.0 - blendOutTime_ / info_.blendOut;
        } else {
            blendingOut_ = false;
            blendOutTime_ = info_.blendOut;
            playing_ = false;
            return 0.0;
        }
    }

    return weight;
}

double CameraShakeState::Scrub(double absoluteSeconds) noexcept {
    InitializePlaying();
    return Update(absoluteSeconds);
}

void CameraShakeState::Stop(bool immediately) noexcept {
    if (immediately || !hasBlendOut_) {
        playing_ = false;
    } else if (!blendingOut_) {
        blendingOut_ = true;
        blendOutTime_ = 0.0;
    }
}

} // namespace rocks
