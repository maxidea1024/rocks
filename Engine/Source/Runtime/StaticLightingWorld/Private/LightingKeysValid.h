#pragma once

#include <Core/Containers/Span.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLighting/Lights/LightBakeLightEntry.h>
#include <StaticLightingWorld/LightingValidityProvider.h>

// 결과에 든 Static 광원(인스턴스 relevantStaticLights·볼륨 includedStaticLights)이 모두 유효한지다
// (Docs/Design/Ignis 11.3절 — 광원 테이블에 없는 광원은 유효하지 않다). find(key)는 그 광원 테이블
// 항목(없으면 null)이다. 키만 알므로 광원 컴포넌트는 null로 묻는다. 등록부의
// FindValidInstance·FindValidVolume이 쓰고, 시험은 편집 자료 없이(쿠킹 패키지는 그 칸이 없다) 직접
// 부른다.
namespace rocks {

template <class Finder>
bool LightingKeysValid(LightingValidityProvider& provider, World& world,
                       Span<const LightBakeKey> lights, const Finder& find) noexcept {
    for (const LightBakeKey& light : lights) {
        const LightBakeLightEntry* entry = find(light);
        if (entry == nullptr || !provider.IsLightValid(world, ObjectHandle{}, light, *entry)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
