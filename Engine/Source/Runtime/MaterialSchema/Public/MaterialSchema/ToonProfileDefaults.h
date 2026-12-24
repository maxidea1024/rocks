#pragma once

#include <Core/Containers/Span.h>

// toon profile의 기본 ramp 키다(Docs/Design/ToonShading 3절, UE FToonProfileStruct 생성자 —
// EN/Private/Rendering/ToonProfile.cpp). 키 사이는 직선이다. 키가 없는 ramp와 렌더러의 기본 행이 이
// 값을 쓰고 ToonProfile::TrySetDefaultRamps가 새 에셋에 채운다.
namespace rocks::material {

// ramp 키 하나다. position은 ramp 가로 위치(0–1), value는 그 위치의 밝기(색 ramp는 r·g·b 공통)다.
struct ToonRampKey {
    float position = 0.0f;
    float value = 0.0f;
};

// 네 단계로 밝아지는 확산 ramp다.
inline Span<const ToonRampKey> ToonDefaultDiffuseRamp() noexcept {
    static constexpr ToonRampKey keys[] = {{0.0f, 0.0f},   {0.25f, 0.0f},  {0.26f, 0.25f},
                                           {0.5f, 0.25f},  {0.51f, 0.5f},  {0.75f, 0.5f},
                                           {0.76f, 0.75f}, {0.99f, 0.75f}, {1.0f, 1.0f}};
    return keys;
}

// 가장 밝은 절반만 남는 하이라이트 ramp다.
inline Span<const ToonRampKey> ToonDefaultSpecularRamp() noexcept {
    static constexpr ToonRampKey keys[] = {{0.0f, 0.0f}, {0.5f, 0.0f}, {0.51f, 1.0f}, {1.0f, 1.0f}};
    return keys;
}

// 값을 그대로 옮기는 ramp다(빗금 분포, 간접 반사).
inline Span<const ToonRampKey> ToonDefaultLinearRamp() noexcept {
    static constexpr ToonRampKey keys[] = {{0.0f, 0.0f}, {1.0f, 1.0f}};
    return keys;
}

// 기본 ramp의 값이다. keys는 position 순이고 바깥은 끝 값이다.
inline float EvaluateToonRampKeys(Span<const ToonRampKey> keys, float position) noexcept {
    float value = keys.IsEmpty() ? 0.0f : keys[0].value;
    for (usize index = 1; index < keys.Size(); ++index) {
        const ToonRampKey& from = keys[index - 1];
        const ToonRampKey& to = keys[index];
        if (position >= to.position) {
            value = to.value;
        } else if (position > from.position) {
            value = from.value + (to.value - from.value) * (position - from.position) /
                                     (to.position - from.position);
        }
    }

    return value;
}

} // namespace rocks::material
