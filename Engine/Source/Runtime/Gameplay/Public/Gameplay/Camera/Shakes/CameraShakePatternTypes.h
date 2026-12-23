#pragma once

#include <Base/Types.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Gameplay/Camera/Shakes/CameraShakePlaySpace.h>
#include <World/PostProcess/PostProcessSettings.h>

namespace rocks {

class CameraDirector;
struct CameraView;

// shake 길이 종류다(UE ECameraShakeDurationType — 37.8.2절). Fixed만 경과 시간으로 끝난다.
// Custom은 패턴이 스스로 끝을 정한다.
enum class CameraShakeDurationType : uint8 {
    Fixed,
    Infinite,
    Custom
};

// 패턴의 길이·blend 정보다(UE FCameraShakeInfo).
struct CameraShakeInfo {
    CameraShakeDurationType durationType = CameraShakeDurationType::Fixed;
    double duration = 0.0;
    double blendIn = 0.0;
    double blendOut = 0.0;
};

// 패턴 시작 인자다(UE FCameraShakePatternStartParams). restarting이면 이미 재생 중인 shake의
// 재시작이다(offset을 다시 정하지 않는다). random은 처음 offset 난수다(shake modifier 소유).
struct CameraShakePatternStartParams {
    explicit CameraShakePatternStartParams(RandomStream& stream) noexcept : random(stream) {
    }

    RandomStream& random;
    bool restarting = false;
    bool overrideDuration = false;
    double duration = 0.0;
};

// 패턴 갱신 인자다(UE FCameraShakePatternUpdateParams·ScrubParams). deltaSeconds는 Update면 이번
// 프레임 길이, Scrub이면 절대 시간이다. view는 적용 전 지금 view, playSpace·userPlaySpaceRotation은
// 인스턴스 값이다(Composite가 자식 결과를 적용할 때 쓴다).
struct CameraShakePatternUpdateParams {
    explicit CameraShakePatternUpdateParams(const CameraView& current) noexcept : view(current) {
    }

    // 결과에 곱할 배율이다(UE GetTotalScale).
    double TotalScale() const noexcept {
        return shakeScale * dynamicScale;
    }

    const CameraView& view;
    double deltaSeconds = 0.0;
    double shakeScale = 1.0;
    double dynamicScale = 1.0;
    CameraShakePlaySpace playSpace = CameraShakePlaySpace::CameraLocal;
    Rotator<double> userPlaySpaceRotation;
    // 후처리 결과를 받을 Director다(UE CameraManager — Composite가 자식 결과를 적용할 때 쓴다).
    // null이면 view에 쓴다.
    CameraDirector* director = nullptr;
};

// 패턴 결과 표지다(UE ECameraShakePatternUpdateResultFlags).
struct CameraShakeResultFlags {
    // 결과가 오프셋이 아니라 view 값 그대로다(배율·제한·재생 공간을 건너뛴다).
    static constexpr uint8 ApplyAsAbsolute = 1u << 0u;
    // 인스턴스 배율을 곱하지 않는다.
    static constexpr uint8 SkipAutoScale = 1u << 1u;
    // 재생 공간을 적용하지 않는다(오프셋을 월드 값으로 더한다).
    static constexpr uint8 SkipAutoPlaySpace = 1u << 2u;
};

// 패턴 결과다(UE FCameraShakePatternUpdateResult): 위치(cm)·회전(도)·fov(도) 오프셋과 표지, 후처리
// 층. 후처리는 postProcessBlendWeight가 0보다 클 때만 적용한다.
struct CameraShakePatternUpdateResult {
    // 오프셋에 배율을 곱한다(UE ApplyScale — 절대 결과는 곱하지 않는다).
    void ApplyScale(double scale) noexcept {
        if ((flags & CameraShakeResultFlags::ApplyAsAbsolute) != 0) {
            return;
        }

        location = location * scale;
        rotation =
            Rotator<double>(rotation.pitch * scale, rotation.yaw * scale, rotation.roll * scale);
        fov *= scale;
        postProcessBlendWeight *= static_cast<float>(scale);
    }

    Vec3d location;
    Rotator<double> rotation;
    double fov = 0.0;
    PostProcessSettings postProcessSettings;
    float postProcessBlendWeight = 0.0f;
    uint8 flags = 0;
};

} // namespace rocks
