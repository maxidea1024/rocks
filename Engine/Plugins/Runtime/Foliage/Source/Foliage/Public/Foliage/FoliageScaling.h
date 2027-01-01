#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 식생을 놓을 때 세 축의 크기를 어떻게 뽑는지다(Docs/Design/Foliage 9.4절 — UE EFoliageScaling).
ROCKS_ENUM(ScriptType)
enum class FoliageScaling : uint8 {
    // X의 구간에서 뽑은 값 하나를 세 축에 쓴다.
    Uniform,
    // 축마다 따로 뽑는다.
    Free,
    // X와 Y가 난수 하나를 나눠 쓴다. 축마다 자기 구간에서 같은 비율의 값이다.
    LockXY,
    // X와 Z가 난수 하나를 나눠 쓴다.
    LockXZ,
    // Y와 Z가 난수 하나를 나눠 쓴다.
    LockYZ
};

} // namespace rocks
