#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Camera/CameraShakeSourceComponent.generated.h>
#include <Gameplay/Camera/CameraShakeSourceComponent.h>
#include <Gameplay/Camera/Shakes/CameraShakeModifier.h>
#include <World/World.h>
#include <Gameplay/Camera/Shakes/CompositeCameraShakePattern.h>
#include <Gameplay/Camera/Shakes/OscillatorCameraShakePattern.h>
#include <Gameplay/GameplayTypes.h>

// camera shake modifier다(Docs/Design/EngineRuntime 37.8.4절 — UE CameraModifier_CameraShake.cpp).
namespace rocks {

namespace {

bool FiniteShakeRotator(const Rotator<double>& rotation) noexcept {
    return math::IsFinite(rotation.pitch) && math::IsFinite(rotation.yaw) &&
           math::IsFinite(rotation.roll);
}

bool ValidShakeParams(const CameraShakeStartParams& params) noexcept {
    return math::IsFinite(params.scale) && FiniteShakeRotator(params.userPlaySpaceRotation) &&
           (!params.overrideDuration || math::IsFinite(params.duration));
}

bool FiniteOscillator(const CameraShakeOscillator& oscillator) noexcept {
    return math::IsFinite(oscillator.amplitude) && math::IsFinite(oscillator.frequency);
}

bool ValidPatternSettings(const CameraShakePatternSettings& settings) noexcept {
    return math::IsFinite(settings.duration) && math::IsFinite(settings.blendInTime) &&
           math::IsFinite(settings.blendOutTime) &&
           math::IsFinite(settings.locationAmplitudeMultiplier) &&
           math::IsFinite(settings.locationFrequencyMultiplier) &&
           math::IsFinite(settings.rotationAmplitudeMultiplier) &&
           math::IsFinite(settings.rotationFrequencyMultiplier) && FiniteOscillator(settings.x) &&
           FiniteOscillator(settings.y) && FiniteOscillator(settings.z) &&
           FiniteOscillator(settings.pitch) && FiniteOscillator(settings.yaw) &&
           FiniteOscillator(settings.roll) && FiniteOscillator(settings.fov);
}

} // namespace

Result<CameraShakeHandle>
CameraShakeModifier::Start(const CameraShakeDefinition& definition,
                           const CameraShakeStartParams& params) noexcept {
    if (definition.patterns.Size() == 0 || !ValidShakeParams(params)) {
        return Result<CameraShakeHandle>::Failure(ErrorCode::InvalidArgument);
    }

    for (const CameraShakePatternSettings& settings : definition.patterns) {
        if (!ValidPatternSettings(settings)) {
            return Result<CameraShakeHandle>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // UE AddCameraShake(CameraModifier_CameraShake.cpp:160–245): single instance면 같은 종류를
    // 재시작한다(길이 덮어쓰기는 넘기지 않는다).
    if (definition.singleInstance) {
        for (const UniquePtr<CameraShake>& shake : shakes_) {
            if (shake->Definition() != &definition) {
                continue;
            }

            CameraShakeStartParams restart = params;
            restart.overrideDuration = false;
            const CameraShakeHandle handle = shake->Handle();
            Enter();
            shake->Start(restart, random_);
            Leave();
            return Result<CameraShakeHandle>::Success(handle);
        }
    }

    UniquePtr<CameraShakePattern> root;
    if (definition.patterns.Size() == 1) {
        auto created =
            UniquePtr<OscillatorCameraShakePattern>::TryMake(*allocator_, definition.patterns[0]);
        if (!created) {
            return Result<CameraShakeHandle>::Failure(created.Error());
        }

        root = UniquePtr<CameraShakePattern>(Move(created.Value()));
    } else {
        auto composite = UniquePtr<CompositeCameraShakePattern>::TryMake(*allocator_, *allocator_);
        if (!composite) {
            return Result<CameraShakeHandle>::Failure(composite.Error());
        }

        for (const CameraShakePatternSettings& settings : definition.patterns) {
            auto child = UniquePtr<OscillatorCameraShakePattern>::TryMake(*allocator_, settings);
            if (!child) {
                return Result<CameraShakeHandle>::Failure(child.Error());
            }

            auto added =
                composite.Value()->AddChild(UniquePtr<CameraShakePattern>(Move(child.Value())));
            if (!added) {
                return Result<CameraShakeHandle>::Failure(added.Error());
            }
        }

        root = UniquePtr<CameraShakePattern>(Move(composite.Value()));
    }

    return Add(Move(root), &definition, params);
}

Result<CameraShakeHandle>
CameraShakeModifier::StartPattern(UniquePtr<CameraShakePattern> root,
                                  const CameraShakeStartParams& params) noexcept {
    if (root.Get() == nullptr || !ValidShakeParams(params)) {
        return Result<CameraShakeHandle>::Failure(ErrorCode::InvalidArgument);
    }

    return Add(Move(root), nullptr, params);
}

Result<CameraShakeHandle> CameraShakeModifier::Add(UniquePtr<CameraShakePattern> root,
                                                   const CameraShakeDefinition* definition,
                                                   const CameraShakeStartParams& params) noexcept {
    if (auto reserved = shakes_.TryReserve(shakes_.Size() + 1); !reserved) {
        return Result<CameraShakeHandle>::Failure(reserved.Error());
    }

    const CameraShakeHandle handle{nextHandle_};
    auto shake = UniquePtr<CameraShake>::TryMake(*allocator_, Move(root), definition, handle);
    if (!shake) {
        return Result<CameraShakeHandle>::Failure(shake.Error());
    }

    ++nextHandle_;
    CameraShake& started = *shake.Value();
    (void)shakes_.TryPushBack(Move(shake.Value()));
    // 시작은 목록에 넣은 뒤다 — 사용자 패턴 Start가 다시 불러도 목록이 맞고, 그 안의 즉시 정지는
    // 이 호출이 끝날 때 정리된다(인스턴스는 그동안 살아 있다).
    Enter();
    started.Start(params, random_);
    Leave();
    return Result<CameraShakeHandle>::Success(handle);
}

void CameraShakeModifier::Leave() noexcept {
    --depth_;
    if (depth_ == 0) {
        RemoveFinished();
    }
}

void CameraShakeModifier::StopAt(usize index, bool immediately) noexcept {
    // 즉시 정지한 shake는 끝난 것이 되어(패턴 계약) 가장 바깥 호출이 끝날 때 RemoveFinished가
    // 정리·제거한다. 사용자 Stop이 목록을 바꿔도 index를 다시 쓰지 않는다.
    (void)immediately;
    Enter();
    shakes_[index]->Stop(immediately);
    Leave();
}

void CameraShakeModifier::Stop(CameraShakeHandle handle, bool immediately) noexcept {
    if (handle.IsNull()) {
        return;
    }

    for (usize i = 0; i < shakes_.Size(); ++i) {
        if (shakes_[i]->Handle() == handle) {
            StopAt(i, immediately);
            return;
        }
    }
}

void CameraShakeModifier::StopAllOf(const CameraShakeDefinition& definition,
                                    bool immediately) noexcept {
    // 정리는 끝에 한 번이다(목록은 그동안 줄지 않는다 — 사용자 Stop이 시작한 것은 늘 수 있다).
    Enter();
    const usize count = shakes_.Size();
    for (usize i = 0; i < count && i < shakes_.Size(); ++i) {
        if (shakes_[i]->Definition() == &definition) {
            StopAt(i, immediately);
        }
    }

    Leave();
}

void CameraShakeModifier::StopAll(bool immediately) noexcept {
    Enter();
    const usize count = shakes_.Size();
    for (usize i = 0; i < count && i < shakes_.Size(); ++i) {
        StopAt(i, immediately);
    }

    Leave();
}

void CameraShakeModifier::StopAllFromSource(const CameraShakeDefinition* definition,
                                            ObjectHandle source, bool immediately) noexcept {
    if (source.IsNull()) {
        return;
    }

    Enter();
    const usize count = shakes_.Size();
    for (usize i = 0; i < count && i < shakes_.Size(); ++i) {
        const CameraShake& shake = *shakes_[i];
        if (shake.Source() == source &&
            (definition == nullptr || shake.Definition() == definition)) {
            StopAt(i, immediately);
        }
    }

    Leave();
}

bool CameraShakeModifier::IsActive(CameraShakeHandle handle) const noexcept {
    if (handle.IsNull()) {
        return false;
    }

    for (const UniquePtr<CameraShake>& shake : shakes_) {
        if (shake->Handle() == handle) {
            return !shake->IsFinished();
        }
    }

    return false;
}

Result<void> CameraShakeModifier::SetScale(CameraShakeHandle handle, double scale) noexcept {
    if (!math::IsFinite(scale)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (UniquePtr<CameraShake>& shake : shakes_) {
        if (!handle.IsNull() && shake->Handle() == handle) {
            shake->SetScale(scale);
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::StaleHandle);
}

void CameraShakeModifier::RemoveFinished() noexcept {
    // 끝난 것을 하나씩 빼고 정리한다. 사용자 Teardown이 다시 불러 목록이 바뀌어도 뒤에서부터 다시
    // 찾는다(Teardown 안 즉시 정지는 깊이 때문에 이 반복이 거둔다).
    for (;;) {
        usize found = shakes_.Size();
        for (usize i = shakes_.Size(); i > 0; --i) {
            if (shakes_[i - 1]->IsFinished()) {
                found = i - 1;
                break;
            }
        }

        if (found == shakes_.Size()) {
            return;
        }

        UniquePtr<CameraShake> removed = Move(shakes_[found]);
        (void)shakes_.TryRemoveAt(found);
        ++depth_;
        removed->Teardown();
        --depth_;
    }
}

bool CameraShakeModifier::OnModifyCamera(double deltaSeconds, CameraView& view) noexcept {
    // UE ModifyCamera(CameraModifier_CameraShake.cpp:68–140): alpha가 0 이하면 멈춘다.
    if (Alpha() <= 0.0) {
        return false;
    }

    // 갱신 중 시작한 shake는 다음 프레임부터 갱신된다(지금 수까지만 돈다). 갱신 중 즉시 정지는
    // 끝난 것으로 남아 아래 정리가 지운다.
    Enter();
    const usize count = shakes_.Size();
    for (usize i = 0; i < count && i < shakes_.Size(); ++i) {
        CameraShake& shake = *shakes_[i];
        double alpha = Alpha();
        const ObjectHandle source = shake.Source();
        if (!source.IsNull()) {
            // 원천 거리 감쇠(UE CameraModifier_CameraShake.cpp:96–101 — 앞 shake가 고친 위치).
            // 원천이 사라졌거나 다른 종류면 잃은 것이다(Stop 없이 정리 — 37.12.3절). 그 밖의
            // 오류는 원천이 살아 있을 수 있어 버리지 않고 이번 갱신만 감쇠 없이 한다.
            auto attenuated = GetWorld()->With<CameraShakeSourceComponent>(
                source, [&](const CameraShakeSourceComponent& component) noexcept {
                    return component.GetAttenuationFactor(view.location);
                });
            if (attenuated) {
                alpha *= attenuated.Value();
            } else if (const ErrorCode error = attenuated.Error();
                       error == ErrorCode::StaleHandle || error == ErrorCode::NotFound ||
                       error == ErrorCode::Destroyed || error == ErrorCode::TypeMismatch) {
                shake.Abandon();
                continue;
            } else {
                Log::Error(LogGameplay,
                           "Camera shake source #{Slot} could not be read for attenuation: "
                           "{Error}",
                           source.slot, ErrorCodeName(error));
            }
        }

        // 후처리 결과는 Director의 Override 층이다. Director를 빌리지 못하는 일은 갱신 중에는 없다.
        auto applied =
            GetWorld()->With<CameraDirector>(Director(), [&](CameraDirector& director) noexcept {
                shake.UpdateAndApply(deltaSeconds, alpha, view, &director);
            });
        if (!applied) {
            Log::Error(LogGameplay, "Camera shakes could not reach their camera director: {Error}",
                       ErrorCodeName(applied.Error()));
        }
    }

    Leave();
    return false;
}

} // namespace rocks
