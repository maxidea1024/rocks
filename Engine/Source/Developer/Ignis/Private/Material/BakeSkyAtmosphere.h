#pragma once

#include "BakeSkyLights.h"

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>

// sky 재질이 읽는 대기다(Docs/Design/Ignis 14.14.5절). 렌더러의 식은 추출이 갖고 있어서 추출이
// 구현하고, 공급(BakeSkySupply)이 부른다.
//
// 스레드: 여러 스레드가 함께 부른다.
namespace rocks::bake_material {

class BakeSkyAtmosphere {
public:
    virtual ~BakeSkyAtmosphere() = default;

    virtual const BakeSkyLights& Lights() const noexcept = 0;

    // direction(단위 벡터가 아니어도 된다) 쪽 하늘의 휘도다. 태양 원반은 없다.
    virtual Vec3d ViewLuminance(const Vec3d& direction) const noexcept = 0;

    // sky light에서 본 위치(translated world cm)에 닿는 대기 광원의 조도다. light는 0이나 1이다.
    virtual Vec3d LightIlluminance(const Vec3d& translatedCm, uint32 light) const noexcept = 0;

    // sky light와 위치(translated world cm) 사이의 대기다. (휘도, 평균 투과율)이다. ndc는 지금 면의
    // 화면 좌표(−1–1, 위가 +)다.
    virtual Vec4d AerialPerspective(const Vec3d& translatedCm, const Vec2d& ndc) const noexcept = 0;
};

} // namespace rocks::bake_material
