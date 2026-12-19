#pragma once

#include "BakeMaterialEvalCommon.h"

#include <MaterialCompiler/MaterialIrTextureSample.h>
#include <MaterialSchema/MaterialDoubleParts.h>

// 생성 원문의 Double 함수(Engine/Shaders/Private/Material/MaterialDouble.rsh — UE
// LWCOperations.ush)를 연산 순서 그대로 옮긴 것이다(Docs/Design/Ignis 14.9.2절 "형"). 값은
// tile × MaterialDoubleTileSize + offset이고 모두 binary32로 계산한다(binary64로 계산하지 않는다 —
// 원문과 값이 달라진다).
namespace rocks::bake_material {

// MaterialDoubleTileSize·MaterialDoubleTileSizeRcp(MaterialDouble.rsh:4–5)다.
inline constexpr float EvalDoubleTileSize = 2097152.0f;
inline constexpr float EvalDoubleTileSizeRcp = 1.0f / 2097152.0f;

// MaterialDoublePromote(tile 0).
inline material::MaterialDoubleParts EvalDoublePromote(float value) noexcept {
    return {0.0f, value};
}

// MaterialDoubleDemote.
inline float EvalDoubleDemote(material::MaterialDoubleParts value) noexcept {
    return value.tile * EvalDoubleTileSize + value.offset;
}

inline material::MaterialDoubleParts EvalDoubleAdd(material::MaterialDoubleParts left,
                                                   material::MaterialDoubleParts right) noexcept {
    return {left.tile + right.tile, left.offset + right.offset};
}

inline material::MaterialDoubleParts
EvalDoubleSubtract(material::MaterialDoubleParts left,
                   material::MaterialDoubleParts right) noexcept {
    return {left.tile - right.tile, left.offset - right.offset};
}

// MaterialDoubleMultiply(UE LWCMultiply — LWCOperations.ush:113–116).
inline material::MaterialDoubleParts
EvalDoubleMultiply(material::MaterialDoubleParts left,
                   material::MaterialDoubleParts right) noexcept {
    return {left.tile * (right.tile * EvalDoubleTileSize + right.offset) + right.tile * left.offset,
            left.offset * right.offset};
}

// MaterialDoubleReciprocal(rcp는 DXC가 1 / x로 내린다).
inline float EvalDoubleReciprocal(material::MaterialDoubleParts value) noexcept {
    return (1.0f / (value.offset * EvalDoubleTileSizeRcp + value.tile)) * EvalDoubleTileSizeRcp;
}

inline material::MaterialDoubleParts
EvalDoubleDivide(material::MaterialDoubleParts left, material::MaterialDoubleParts right) noexcept {
    const float inverse = EvalDoubleReciprocal(right);
    return {left.tile * inverse, left.offset * inverse};
}

inline material::MaterialDoubleParts
EvalDoubleNegate(material::MaterialDoubleParts value) noexcept {
    return {-value.tile, -value.offset};
}

// 비교의 두 변이다((tileL − tileR) × T 대 offsetR − offsetL — UE LWC_COMPARE_OP).
inline float EvalDoubleCompareLeft(material::MaterialDoubleParts left,
                                   material::MaterialDoubleParts right) noexcept {
    return (left.tile - right.tile) * EvalDoubleTileSize;
}

inline float EvalDoubleCompareRight(material::MaterialDoubleParts left,
                                    material::MaterialDoubleParts right) noexcept {
    return right.offset - left.offset;
}

inline bool EvalDoubleLess(material::MaterialDoubleParts left,
                           material::MaterialDoubleParts right) noexcept {
    return EvalDoubleCompareLeft(left, right) < EvalDoubleCompareRight(left, right);
}

inline bool EvalDoubleGreater(material::MaterialDoubleParts left,
                              material::MaterialDoubleParts right) noexcept {
    return EvalDoubleCompareLeft(left, right) > EvalDoubleCompareRight(left, right);
}

// MaterialDoubleMin·Max(Less·Greater로 고른다).
inline material::MaterialDoubleParts EvalDoubleMin(material::MaterialDoubleParts left,
                                                   material::MaterialDoubleParts right) noexcept {
    return EvalDoubleLess(left, right) ? left : right;
}

inline material::MaterialDoubleParts EvalDoubleMax(material::MaterialDoubleParts left,
                                                   material::MaterialDoubleParts right) noexcept {
    return EvalDoubleGreater(left, right) ? left : right;
}

inline material::MaterialDoubleParts EvalDoubleAbs(material::MaterialDoubleParts value) noexcept {
    return EvalDoubleLess(value, EvalDoublePromote(0.0f)) ? EvalDoubleNegate(value) : value;
}

// MaterialDoubleIntegerTile(UE LWCMakeIntTile — LWCOperations.ush:13–17).
inline material::MaterialDoubleParts
EvalDoubleIntegerTile(material::MaterialDoubleParts value) noexcept {
    const float integer = EvalFloor(value.tile);
    return {integer, (value.tile - integer) * EvalDoubleTileSize + value.offset};
}

// MaterialDoubleApplyAddressMode 한 성분(mode 1 Wrap은 frac(tile × T) + offset, 그 밖은 Demote).
inline float EvalDoubleApplyAddressMode(material::MaterialDoubleParts value, uint32 mode) noexcept {
    if (mode == material::IrAddressModeWrap) {
        return EvalFrac(value.tile * EvalDoubleTileSize) + value.offset;
    }

    return EvalDoubleDemote(value);
}

// 칸의 Double 성분 하나를 읽고 쓴다(tile, offset 두 word).
inline material::MaterialDoubleParts EvalReadDouble(const uint32* words,
                                                    uint32 component) noexcept {
    return {EvalFloat(words[component * EvalDoubleWords]),
            EvalFloat(words[component * EvalDoubleWords + 1])};
}

inline void EvalWriteDouble(uint32* words, uint32 component,
                            material::MaterialDoubleParts value) noexcept {
    words[component * EvalDoubleWords] = EvalBits(value.tile);
    words[component * EvalDoubleWords + 1] = EvalBits(value.offset);
}

} // namespace rocks::bake_material
