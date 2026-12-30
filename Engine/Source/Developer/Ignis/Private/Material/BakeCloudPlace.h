#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Renderer/VolumetricCloudMediumPoint.h>

// 구름 공급이 한 묶음에서 읽는 자료다(Docs/Design/Ignis 14.13.4절).
namespace rocks::bake_material {

struct BakeCloudPlace {
    // 관측 위치(sky light, world cm)다. 광선은 모두 여기서 시작한다.
    Vec3d cameraCm;
    // 칸마다의 표본점이다.
    Span<const render::VolumetricCloudMediumPoint> points;
    // 칸마다의 보수 밀도(출력 6의 네 성분)다. 비면 모두 1이다(출력 6을 평가하는 동안과, 출력 6이
    // 없는 머티리얼).
    Span<const Vec4> conservativeDensity;
};

} // namespace rocks::bake_material
