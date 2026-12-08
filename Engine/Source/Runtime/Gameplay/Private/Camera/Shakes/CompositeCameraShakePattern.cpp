#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Camera/Shakes/CameraShake.h>
#include <Gameplay/Camera/Shakes/CompositeCameraShakePattern.h>

// Composite shake 패턴이다(Docs/Design/EngineRuntime 37.8.2절 — UE EngineCameras
// CompositeCameraShakePattern.cpp).
namespace rocks {

Result<void> CompositeCameraShakePattern::AddChild(UniquePtr<CameraShakePattern> child) noexcept {
    if (child.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return children_.TryPushBack(Move(child));
}

CameraShakeInfo CompositeCameraShakePattern::Info() const noexcept {
    // UE GetShakePatternInfoImpl: 무한이 하나면 무한, 아니면 가장 긴 길이(Custom이 있으면
    // Custom). blend는 자식이 맡는다.
    CameraShakeInfo info;
    info.durationType = CameraShakeDurationType::Fixed;
    for (const UniquePtr<CameraShakePattern>& child : children_) {
        const CameraShakeInfo childInfo = child->Info();
        if (childInfo.durationType == CameraShakeDurationType::Infinite) {
            info.durationType = CameraShakeDurationType::Infinite;
            info.duration = 0.0;
            break;
        }

        info.duration = math::Max(info.duration, childInfo.duration);
        if (childInfo.durationType == CameraShakeDurationType::Custom) {
            info.durationType = CameraShakeDurationType::Custom;
        }
    }

    return info;
}

void CompositeCameraShakePattern::Start(const CameraShakePatternStartParams& params) noexcept {
    for (UniquePtr<CameraShakePattern>& child : children_) {
        child->Start(params);
    }
}

void CompositeCameraShakePattern::Update(const CameraShakePatternUpdateParams& params,
                                         CameraShakePatternUpdateResult& result) noexcept {
    CameraView working = params.view;
    for (UniquePtr<CameraShakePattern>& child : children_) {
        if (child->IsFinished()) {
            continue;
        }

        CameraShakePatternUpdateParams childParams(working);
        childParams.deltaSeconds = params.deltaSeconds;
        childParams.shakeScale = params.shakeScale;
        childParams.dynamicScale = params.dynamicScale;
        childParams.playSpace = params.playSpace;
        childParams.userPlaySpaceRotation = params.userPlaySpaceRotation;
        CameraShakePatternUpdateResult childResult;
        child->Update(childParams, childResult);
        if (!child->IsFinished()) {
            CameraShake::ApplyResult(params.TotalScale(), params.playSpace,
                                     params.userPlaySpaceRotation, childResult, working);
        }
    }

    result.location = working.location;
    result.rotation = working.rotation;
    result.fov = working.fov;
    result.flags = CameraShakeResultFlags::ApplyAsAbsolute;
}

void CompositeCameraShakePattern::Scrub(const CameraShakePatternUpdateParams& params,
                                        CameraShakePatternUpdateResult& result) noexcept {
    // UE: 끝난 자식도 부르고 자식에게는 원래 view를 넘긴다.
    CameraView working = params.view;
    for (UniquePtr<CameraShakePattern>& child : children_) {
        CameraShakePatternUpdateResult childResult;
        child->Scrub(params, childResult);
        if (!child->IsFinished()) {
            CameraShake::ApplyResult(params.TotalScale(), params.playSpace,
                                     params.userPlaySpaceRotation, childResult, working);
        }
    }

    result.location = working.location;
    result.rotation = working.rotation;
    result.fov = working.fov;
    result.flags = CameraShakeResultFlags::ApplyAsAbsolute;
}

bool CompositeCameraShakePattern::IsFinished() const noexcept {
    for (const UniquePtr<CameraShakePattern>& child : children_) {
        if (!child->IsFinished()) {
            return false;
        }
    }

    return true;
}

void CompositeCameraShakePattern::Stop(bool immediately) noexcept {
    for (UniquePtr<CameraShakePattern>& child : children_) {
        child->Stop(immediately);
    }
}

void CompositeCameraShakePattern::Teardown() noexcept {
    for (UniquePtr<CameraShakePattern>& child : children_) {
        child->Teardown();
    }
}

} // namespace rocks
