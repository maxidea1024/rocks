#include <StaticLightingWorld/LightingValidityProvider.h>

// 에디터 조명 유효성 hook의 프로세스 자리다(Docs/Design/Ignis 11.3.1·14.6.8절).
namespace rocks {

namespace {

// 게임 스레드 전용이라 원자 값이 아니다(Set·Get 모두 게임 스레드).
LightingValidityProvider* lightingValidityProvider = nullptr;

} // namespace

LightingValidityProvider* SetLightingValidityProvider(LightingValidityProvider* provider) noexcept {
    LightingValidityProvider* previous = lightingValidityProvider;
    lightingValidityProvider = provider;
    return previous;
}

LightingValidityProvider* GetLightingValidityProvider() noexcept {
    return lightingValidityProvider;
}

} // namespace rocks
