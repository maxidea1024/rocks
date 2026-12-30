#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <PoseRetarget/RetargetGameValueKind.h>

namespace rocks {

// 게임이 이번 프레임에 주는 값 하나다(Docs/Design/PoseRetarget 5.2절). 이름과 종류는 에셋의
// PoseRetarget::gameValues에 적은 것이어야 한다.
//
//   const RetargetGameValue values[] = {RetargetGameValue::Number(aimName, aimAmount),
//                                       RetargetGameValue::Vector(recoilName, recoil)};
//   input.gameValues = values;
struct ROCKS_POSERETARGET_API RetargetGameValue {
    // 회전의 x, y, z, w다.
    static constexpr usize MaxComponents = 4;

    static RetargetGameValue Number(Name name, double value) noexcept;
    static RetargetGameValue Bool(Name name, bool value) noexcept;
    static RetargetGameValue Vector(Name name, const Vec3d& value) noexcept;
    // 길이는 1이 아니어도 된다.
    static RetargetGameValue Rotation(Name name, const Quatd& value) noexcept;

    // 유한하고, 회전이면 길이가 있는지다. 아니면 주지 않은 값으로 본다.
    bool IsUsable() const noexcept;

    Name name;
    RetargetGameValueKind kind = RetargetGameValueKind::Number;
    // 종류가 쓰는 앞의 칸만 본다. 참은 1이다.
    double components[MaxComponents] = {};
};

} // namespace rocks
