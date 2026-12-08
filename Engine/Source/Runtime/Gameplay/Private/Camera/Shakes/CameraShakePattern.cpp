#include <Gameplay/Camera/Shakes/CameraShakePattern.h>

// camera shake 패턴 기본 구현이다(Docs/Design/EngineRuntime 37.8.2절 — UE CameraShakeBase.cpp
// UCameraShakePattern 기본 Impl).
namespace rocks {

CameraShakeInfo CameraShakePattern::Info() const noexcept {
    return {};
}

void CameraShakePattern::Start(const CameraShakePatternStartParams& params) noexcept {
    (void)params;
}

void CameraShakePattern::Update(const CameraShakePatternUpdateParams& params,
                                CameraShakePatternUpdateResult& result) noexcept {
    (void)params;
    (void)result;
}

void CameraShakePattern::Scrub(const CameraShakePatternUpdateParams& params,
                               CameraShakePatternUpdateResult& result) noexcept {
    (void)params;
    (void)result;
}

bool CameraShakePattern::IsFinished() const noexcept {
    return true;
}

void CameraShakePattern::Stop(bool immediately) noexcept {
    (void)immediately;
}

void CameraShakePattern::Teardown() noexcept {
}

} // namespace rocks
