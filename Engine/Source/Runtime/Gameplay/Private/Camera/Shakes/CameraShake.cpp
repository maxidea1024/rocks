#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Camera/Shakes/CameraShake.h>

// camera shake 인스턴스다(Docs/Design/EngineRuntime 37.8.3절 — UE CameraShakeBase.cpp·
// CameraAnimationHelper.cpp).
namespace rocks {

namespace {

// shake 결과 pitch 한계(도 — UE ApplyLimits)다.
constexpr double ShakePitchLimit = 89.9;

} // namespace

void CameraShake::Start(const CameraShakeStartParams& params, RandomStream& random) noexcept {
    // UE StartShake(CameraShakeBase.cpp:316–345).
    scale_ = params.scale;
    playSpace_ = params.playSpace;
    userPlaySpaceRotation_ = params.playSpace == CameraShakePlaySpace::UserDefined
                                 ? params.userPlaySpaceRotation
                                 : Rotator<double>();
    // 재시작은 원천을 새 값으로 바꾼다(UE CameraModifier_CameraShake.cpp:245).
    source_ = params.source;
    abandoned_ = false;
    const bool restarting = active_;
    active_ = true;
    CameraShakePatternStartParams start(random);
    start.restarting = restarting;
    start.overrideDuration = params.overrideDuration;
    start.duration = params.duration;
    root_->Start(start);
}

void CameraShake::Apply(bool scrub, double seconds, double alpha, CameraView& view,
                        CameraDirector* director) noexcept {
    if (!active_) {
        return;
    }

    CameraShakePatternUpdateParams params(view);
    params.deltaSeconds = seconds;
    params.shakeScale = scale_;
    params.dynamicScale = alpha;
    params.playSpace = playSpace_;
    params.userPlaySpaceRotation = userPlaySpaceRotation_;
    params.director = director;
    CameraShakePatternUpdateResult result;
    if (scrub) {
        root_->Scrub(params, result);
    } else {
        root_->Update(params, result);
    }

    if (!root_->IsFinished()) {
        ApplyResult(params.TotalScale(), playSpace_, userPlaySpaceRotation_, result, view,
                    director);
    }
}

void CameraShake::UpdateAndApply(double deltaSeconds, double alpha, CameraView& view,
                                 CameraDirector* director) noexcept {
    Apply(false, deltaSeconds, alpha, view, director);
}

void CameraShake::ScrubAndApply(double absoluteSeconds, double alpha, CameraView& view,
                                CameraDirector* director) noexcept {
    Apply(true, absoluteSeconds, alpha, view, director);
}

void CameraShake::Stop(bool immediately) noexcept {
    if (active_) {
        root_->Stop(immediately);
    }
}

void CameraShake::Teardown() noexcept {
    root_->Teardown();
    active_ = false;
}

bool CameraShake::IsFinished() const noexcept {
    return abandoned_ || root_->IsFinished();
}

void CameraShake::ApplyResult(double scale, CameraShakePlaySpace playSpace,
                              const Rotator<double>& userPlaySpaceRotation,
                              const CameraShakePatternUpdateResult& result, CameraView& view,
                              CameraDirector* director) noexcept {
    // UE ApplyResult(CameraShakeBase.cpp:420–470).
    CameraShakePatternUpdateResult applied = result;
    if ((applied.flags & CameraShakeResultFlags::ApplyAsAbsolute) == 0) {
        if ((applied.flags & CameraShakeResultFlags::SkipAutoScale) == 0) {
            applied.ApplyScale(scale);
        }

        // UE ApplyLimits: 결과 pitch를 ±89.9 안에 둔다.
        const double viewPitch = Rotator<double>::NormalizeAxis(view.rotation.pitch);
        const double offsetPitch = Rotator<double>::NormalizeAxis(applied.rotation.pitch);
        applied.rotation.pitch = Rotator<double>::ClampAngle(viewPitch + offsetPitch,
                                                             -ShakePitchLimit, ShakePitchLimit) -
                                 viewPitch;
        if ((applied.flags & CameraShakeResultFlags::SkipAutoPlaySpace) == 0) {
            // UE ApplyPlaySpace·FCameraAnimationHelper::ApplyOffset.
            const Quatd camera = view.rotation.ToQuaternion();
            const Quatd offset = applied.rotation.ToQuaternion();
            Quatd rotation;
            if (playSpace == CameraShakePlaySpace::CameraLocal) {
                applied.location = view.location + camera.RotateVector(applied.location);
                rotation = camera * offset;
            } else {
                const Quatd space = userPlaySpaceRotation.ToQuaternion();
                applied.location = view.location + space.RotateVector(applied.location);
                rotation = space * offset * space.Conjugate() * camera;
            }

            auto normalized = rotation.TryNormalize();
            auto rotator = normalized ? Rotator<double>::TryFromQuaternion(normalized.Value())
                                      : Result<Rotator<double>>::Failure(normalized.Error());
            if (!rotator) {
                // 단위 회전의 곱이라 실패하지 않는다 — 계약 위반이므로 크게 알리고 회전
                // 오프셋만 버린다.
                Log::Error(LogGameplay, "Camera shake rotation could not be composed: {Error}",
                           ErrorCodeName(rotator.Error()));
                applied.rotation = view.rotation;
            } else {
                applied.rotation = rotator.Value();
            }

            applied.flags |= CameraShakeResultFlags::ApplyAsAbsolute;
            applied.fov = view.fov + applied.fov;
        }
    }

    if ((applied.flags & CameraShakeResultFlags::ApplyAsAbsolute) != 0) {
        view.location = applied.location;
        view.rotation = applied.rotation;
        view.fov = applied.fov;
    } else {
        view.location = view.location + applied.location;
        view.rotation = Rotator<double>(view.rotation.pitch + applied.rotation.pitch,
                                        view.rotation.yaw + applied.rotation.yaw,
                                        view.rotation.roll + applied.rotation.roll);
        view.fov += applied.fov;
    }

    if (applied.postProcessBlendWeight > 0.0f) {
        if (director != nullptr) {
            // UE r.CameraShake.LegacyPostProcessBlending 0(기본)과 같다. 할당 실패는 Director가
            // 알린다.
            (void)director->AddPostProcessLayer(applied.postProcessSettings,
                                                applied.postProcessBlendWeight,
                                                PostProcessLayerOrder::Override);
        } else {
            view.postProcessSettings = applied.postProcessSettings;
            view.postProcessBlendWeight = applied.postProcessBlendWeight;
        }
    }
}

} // namespace rocks
