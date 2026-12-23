#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Camera/CameraModifier.h>
#include <World/World.h>

// CameraModifier다(Docs/Design/EngineRuntime 37.4절 — UE CameraModifier.cpp).
namespace rocks {

namespace {

// alpha 시간으로 받을 수 있는 값이다(음수·비유한은 0 — 바로 간다).
double SanitizeAlphaTime(double seconds) noexcept {
    return math::IsFinite(seconds) && seconds > 0.0 ? seconds : 0.0;
}

} // namespace

void CameraModifier::SetAlphaInTime(double seconds) noexcept {
    alphaInTime_ = SanitizeAlphaTime(seconds);
}

void CameraModifier::SetAlphaOutTime(double seconds) noexcept {
    alphaOutTime_ = SanitizeAlphaTime(seconds);
}

void CameraModifier::DisableModifier(bool immediate) noexcept {
    if (immediate) {
        disabled_ = true;
        pendingDisable_ = false;
    } else if (!disabled_) {
        pendingDisable_ = true;
    }
}

void CameraModifier::EnableModifier() noexcept {
    disabled_ = false;
    pendingDisable_ = false;
}

void CameraModifier::ToggleModifier() noexcept {
    if (disabled_) {
        EnableModifier();
    } else {
        DisableModifier();
    }
}

ObjectHandle CameraModifier::ViewTarget() const noexcept {
    if (world_ == nullptr) {
        return ObjectHandle();
    }

    auto target = world_->With<CameraDirector>(
        director_, [](const CameraDirector& director) noexcept { return director.ViewTarget(); });
    return target ? target.Value() : ObjectHandle();
}

bool CameraModifier::ModifyCamera(double deltaSeconds, CameraView& view) noexcept {
    UpdateAlpha(deltaSeconds);
    const bool stop = OnModifyCamera(deltaSeconds, view);
    // 후처리 층(UE CameraModifier.cpp:37–48 — 카메라 설정 아래인 Base다).
    if (world_ != nullptr) {
        float weight = 0.0f;
        PostProcessSettings settings;
        OnModifyPostProcess(deltaSeconds, weight, settings);
        if (weight > 0.0f) {
            (void)world_->With<CameraDirector>(
                director_, [&settings, weight](CameraDirector& director) noexcept {
                    // 할당 실패는 Director가 알린다.
                    (void)director.AddPostProcessLayer(settings, weight);
                });
        }
    }

    // 꺼짐 대기이고 다 빠졌으면 정말 끈다(UE CameraModifier.cpp — ModifyCamera 끝).
    if (pendingDisable_ && alpha_ <= 0.0) {
        DisableModifier(true);
    }

    return stop;
}

bool CameraModifier::ProcessViewRotation(ObjectHandle viewTarget, double deltaSeconds,
                                         Rotator<double>& rotation,
                                         Rotator<double>& deltaRotation) noexcept {
    (void)viewTarget;
    (void)deltaSeconds;
    (void)rotation;
    (void)deltaRotation;
    return false;
}

bool CameraModifier::OnModifyCamera(double deltaSeconds, CameraView& view) noexcept {
    (void)deltaSeconds;
    (void)view;
    return false;
}

void CameraModifier::OnModifyPostProcess(double deltaSeconds, float& weight,
                                         PostProcessSettings& settings) noexcept {
    (void)deltaSeconds;
    (void)weight;
    (void)settings;
}

double CameraModifier::TargetAlpha() const noexcept {
    return pendingDisable_ ? 0.0 : 1.0;
}

void CameraModifier::UpdateAlpha(double deltaSeconds) noexcept {
    const double target = TargetAlpha();
    const double blendTime = target == 0.0 ? alphaOutTime_ : alphaInTime_;
    if (blendTime <= 0.0) {
        alpha_ = target;
    } else if (alpha_ > target) {
        alpha_ = math::Max(alpha_ - deltaSeconds / blendTime, target);
    } else {
        alpha_ = math::Min(alpha_ + deltaSeconds / blendTime, target);
    }
}

void CameraModifier::Attach(CameraDirector& director) noexcept {
    director_ = director.Handle();
    world_ = &director.GetWorld();
}

} // namespace rocks
