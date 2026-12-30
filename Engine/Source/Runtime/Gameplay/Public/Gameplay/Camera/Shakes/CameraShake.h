#pragma once

#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/UniquePtr.h>
#include <Gameplay/Camera/Shakes/CameraShakeHandle.h>
#include <Gameplay/Camera/Shakes/CameraShakePattern.h>
#include <Gameplay/Camera/Shakes/CameraShakeStartParams.h>

namespace rocks {

struct CameraShakeDefinition;

// 재생 중인 camera shake 하나다(UE UCameraShakeBase 인스턴스 — Docs/Design/EngineRuntime
// 37.8.3절). root 패턴을 소유하고, 배율·재생 공간을 들고 프레임마다 결과를 view에 적용한다.
// CameraShakeModifier가 만들고 끝나면 파괴한다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAY_API CameraShake {
public:
    // definition은 종류 비교용 주소다(사용자 패턴이면 null — 읽지 않는다).
    CameraShake(UniquePtr<CameraShakePattern> root, const CameraShakeDefinition* definition,
                CameraShakeHandle handle) noexcept
        : root_(Move(root)), definition_(definition), handle_(handle) {
    }

    CameraShake(const CameraShake&) = delete;
    CameraShake& operator=(const CameraShake&) = delete;

    // 시작·재시작한다(UE StartShake). 이미 활성이면 root를 재시작으로 부른다.
    void Start(const CameraShakeStartParams& params, RandomStream& random) noexcept;

    // root를 dt만큼 갱신해 끝나지 않았으면 결과를 view에 적용한다(UE UpdateAndApplyCameraShake).
    // 배율은 shake 배율 × alpha다.
    void UpdateAndApply(double deltaSeconds, double alpha, CameraView& view,
                        CameraDirector* director = nullptr) noexcept;

    // 처음부터 absoluteSeconds까지 간 결과를 view에 적용한다(UE ScrubAndApplyCameraShake).
    void ScrubAndApply(double absoluteSeconds, double alpha, CameraView& view,
                       CameraDirector* director = nullptr) noexcept;

    // 멈춘다(UE StopShake). immediately가 아니면 blend out한다.
    void Stop(bool immediately) noexcept;

    // 정리하고 활성을 끈다(UE TeardownShake).
    void Teardown() noexcept;

    // root가 끝났거나 원천을 잃어 버려졌는지다.
    bool IsFinished() const noexcept;

    // 원천을 잃었다고 표시한다(37.12.3절 — Stop 없이 끝난 것이 되어 정리된다). 다시 시작하면
    // 지워진다.
    void Abandon() noexcept {
        abandoned_ = true;
    }

    // shake 원천 Component다(없으면 null — 시작·재시작 인자의 source).
    ObjectHandle Source() const noexcept {
        return source_;
    }

    bool IsActive() const noexcept {
        return active_;
    }

    double Scale() const noexcept {
        return scale_;
    }

    // 배율을 바꾼다(UE ShakeScale 쓰기 — 다음 갱신부터).
    void SetScale(double scale) noexcept {
        scale_ = scale;
    }

    CameraShakePlaySpace PlaySpace() const noexcept {
        return playSpace_;
    }

    const CameraShakeDefinition* Definition() const noexcept {
        return definition_;
    }

    CameraShakeHandle Handle() const noexcept {
        return handle_;
    }

    CameraShakePattern& RootPattern() const noexcept {
        return *root_;
    }

    // 패턴 결과를 view에 적용한다(UE ApplyResult — 37.8.3절): 절대가 아니면 배율(SkipAutoScale이
    // 없을 때)·pitch 제한·재생 공간(SkipAutoPlaySpace가 없을 때)을 거쳐 절대 값으로 바꾼 뒤,
    // 절대면 view 값을 바꾸고 아니면 더한다. userPlaySpaceRotation은 UserDefined일 때만 쓴다.
    // 후처리(가중치 > 0)는 director의 Override 층으로 더하고, director가 null이면 view에 쓴다.
    static void ApplyResult(double scale, CameraShakePlaySpace playSpace,
                            const Rotator<double>& userPlaySpaceRotation,
                            const CameraShakePatternUpdateResult& result, CameraView& view,
                            CameraDirector* director = nullptr) noexcept;

private:
    void Apply(bool scrub, double seconds, double alpha, CameraView& view,
               CameraDirector* director) noexcept;

    UniquePtr<CameraShakePattern> root_;
    const CameraShakeDefinition* definition_ = nullptr;
    CameraShakeHandle handle_;
    double scale_ = 1.0;
    CameraShakePlaySpace playSpace_ = CameraShakePlaySpace::CameraLocal;
    Rotator<double> userPlaySpaceRotation_;
    ObjectHandle source_;
    bool active_ = false;
    bool abandoned_ = false;
};

} // namespace rocks
