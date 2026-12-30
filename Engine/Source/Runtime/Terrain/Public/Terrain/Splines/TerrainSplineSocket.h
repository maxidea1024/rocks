#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>

namespace rocks {

// segment의 끝이 붙는, 점 메시의 socket이다(Docs/Design/Terrain 8.13.2절). 자리와 회전은 메시의
// 좌표고 메시 에셋에서 옮겨 적은 값이다: 곡선을 구할 때 에셋을 읽지 않는다. 이름이 비면 점의
// 자리에 바로 붙고 다른 값은 뜻이 없다.
struct TerrainSplineSocket {
    Name name;
    Vec3d location;
    Rotator<double> rotation;

    bool IsFinite() const noexcept {
        return location.IsFinite() && rotation.IsFinite();
    }

    friend bool operator==(const TerrainSplineSocket&,
                           const TerrainSplineSocket&) noexcept = default;
};

} // namespace rocks
