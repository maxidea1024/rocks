#include <StaticLightingWorld/LightingValidityProvider.h>
#include "LightingValiditySerial.h"

// 에디터 조명 유효성 hook의 프로세스 자리다(Docs/Design/Ignis 11.3.1·14.6.8절).
namespace rocks {

namespace {

// 게임 스레드 전용이라 원자 값이 아니다(Set·Get 모두 게임 스레드).
LightingValidityProvider* lightingValidityProvider = nullptr;
uint64 lightingValiditySerial = 0;

} // namespace

LightingValidityProvider* SetLightingValidityProvider(LightingValidityProvider* provider) noexcept {
    LightingValidityProvider* previous = lightingValidityProvider;
    if (previous != provider) {
        lightingValidityProvider = provider;
        ++lightingValiditySerial;
    }

    return previous;
}

uint64 LightingValiditySerial() noexcept {
    return lightingValiditySerial;
}

LightingValidityProvider* GetLightingValidityProvider() noexcept {
    return lightingValidityProvider;
}

} // namespace rocks
