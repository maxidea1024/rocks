#pragma once

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <StaticLighting/LightBakeKey.h>

// LevelLightingRegistry의 구현 파일들이 함께 쓰는 상수다.
namespace rocks {

inline constexpr LogCategory LogLevelLightingRegistry{"StaticLightingWorld"};

// 찾지 못한 위치다.
inline constexpr usize LevelLightingNoIndex = NumericLimits<usize>::Max();

// 굽기 키의 Guid 꼴이다(Warning 인자·테이블 키 — high·low 그대로).
inline Guid LevelLightingKeyGuid(const LightBakeKey& key) noexcept {
    return Guid{key.high, key.low};
}

} // namespace rocks
