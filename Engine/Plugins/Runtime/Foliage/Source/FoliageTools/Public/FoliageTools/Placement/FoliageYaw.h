#pragma once

#include <Core/Math/Quaternion.h>

namespace rocks {

// rotation의 기울기는 그대로 두고 위 축(+Z) 둘레의 회전만 yawDegrees로 바꾼다(Docs/Design/Foliage
// 9.4절). quaternion을 Z축 비틀림과 나머지로 나눠 비틀림만 바꾸므로, 오일러 각으로 바꿨다 돌아올
// 때와 달리 pitch가 90도를 넘는 회전도 뒤집히지 않는다. rotation은 단위 quaternion이다.
//
// 예: WithFoliageYaw(Rotator<float>(120, 30, 0).ToQuaternion(), 0)은 Rotator<float>(120, 0, 0)의
// 회전이다.
ROCKS_FOLIAGETOOLS_API Quaternion<float> WithFoliageYaw(const Quaternion<float>& rotation,
                                                        float yawDegrees) noexcept;

// 반대로 +Z 둘레의 회전은 그대로 두고 기울기를 pitchDegrees만의 것으로 바꾼다. 정확히 뒤집힌 회전은
// yaw가 정해지지 않으므로 0으로 본다.
//
// 예: WithFoliagePitch(Rotator<float>(10, 30, 0).ToQuaternion(), 5)는 Rotator<float>(5, 30, 0)의
// 회전이다.
ROCKS_FOLIAGETOOLS_API Quaternion<float> WithFoliagePitch(const Quaternion<float>& rotation,
                                                          float pitchDegrees) noexcept;

} // namespace rocks
