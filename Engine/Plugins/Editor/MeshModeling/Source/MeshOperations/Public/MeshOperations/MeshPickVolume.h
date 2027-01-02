#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 화면의 네모가 만드는 공간이다(Docs/Design/MeshModeling 7.2절). 네 옆면과 시점 앞의 면으로
// 둘러싸인다.
struct MeshPickVolume {
    // Dot(normal, point) >= offset이면 그 면의 안쪽이다.
    struct Side {
        Vec3d normal{};
        double offset = 0.0;
    };

    static constexpr int SideCount = 5;

    Side sides[SideCount];
};

} // namespace rocks
