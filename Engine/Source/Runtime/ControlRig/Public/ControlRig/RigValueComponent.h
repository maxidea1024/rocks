#pragma once

#include <Base/Types.h>
#include <ControlRig/RigValueType.h>

namespace rocks {

// 값에서 따로 이을 수 있는 부분이다. 예: 변환의 Translation만 읽어 벡터 핀에 잇는다. 번호는
// 저장하는 값이라 바꾸지 않는다.
enum class RigValueComponent : uint8 {
    Whole = 0,
    X = 1,
    Y = 2,
    Z = 3,
    W = 4,
    Pitch = 5,
    Yaw = 6,
    Roll = 7,
    Red = 8,
    Green = 9,
    Blue = 10,
    Alpha = 11,
    // 변환의 성분이다. Rotation은 사원수다.
    Translation = 12,
    Rotation = 13,
    Scale = 14,
    TranslationX = 15,
    TranslationY = 16,
    TranslationZ = 17,
    ScaleX = 18,
    ScaleY = 19,
    ScaleZ = 20
};

inline constexpr uint32 RigValueComponentCount = 21;

// 성분이 값 안의 어디에 있는지다.
struct RigComponentLayout {
    RigValueType type = RigValueType::Float;
    uint32 offset = 0;
    // 색의 성분이다. 밖에서는 Float이지만 메모리에는 float다.
    bool isSinglePrecision = false;
};

// type에 component가 있으면 참이고 out에 자리를 적는다.
ROCKS_CONTROLRIG_API bool FindRigValueComponent(RigValueType type, RigValueComponent component,
                                                RigComponentLayout& out) noexcept;

} // namespace rocks
