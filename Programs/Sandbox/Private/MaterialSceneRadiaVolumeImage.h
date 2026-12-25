#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Renderer/RadiaTranslucencyLayout.h>

namespace sandbox::radia_test {

// 간접광 볼륨의 한 자리의 빛이다.
struct RadiaVolumeLight {
    rocks::Vec3d average = rocks::Vec3d::Zero();
    // 밝기(휘도) × 방향의 평균이다.
    rocks::Vec3d moment = rocks::Vec3d::Zero();
    // 값이 있는 칸의 비율이다.
    double valid = 0.0;
};

// 되읽은 간접광 볼륨(RGBA16Float, 줄 사이 빈 곳 없음)이다. 셰이더의 SampleRadiaTranslucency와 같은
// 자리를 읽는다. texels는 이 객체보다 오래 살아야 한다.
//
// 사용 예:
//   const radia_test::RadiaVolumeImage volume(texels, layout);
//   if (volume.IsComplete()) { ... volume.OnRay(column, row, viewDepth).average ... }
class RadiaVolumeImage {
public:
    RadiaVolumeImage(const rocks::Array<rocks::uint8>& texels,
                     const rocks::render::RadiaTranslucencyLayout& layout) noexcept;

    bool IsComplete() const noexcept;

    RadiaVolumeLight Cell(const rocks::IntVec3& cell) const noexcept;

    // at은 칸 좌표다. 칸의 가운데가 0.5다.
    RadiaVolumeLight Sample(const rocks::Vec3d& at) const noexcept;

    // 화소의 광선 위에서 view 깊이(cm)가 depth인 자리다.
    RadiaVolumeLight OnRay(rocks::uint32 column, rocks::uint32 row, double depth) const noexcept;

private:
    rocks::int32 CellsAlong(rocks::uint32 axis) const noexcept;

    const rocks::Array<rocks::uint8>& texels_;
    rocks::render::RadiaTranslucencyLayout layout_;
};

} // namespace sandbox::radia_test
