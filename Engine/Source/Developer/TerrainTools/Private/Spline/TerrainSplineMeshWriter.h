#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Hash/ContentHash.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;
struct TerrainSplineMeshPlacement;
struct TerrainSplineNetwork;

// 놓을 메시 하나의 값을 컴포넌트에 넣는다(Docs/Design/Terrain 8.13.6절). 값은 placement와, 그것이
// 가리키는 network의 메시, 머티리얼과 설정이다.
//
// 사용 예:
//   const TerrainSplineMeshWriter writer(network, placement, origin);
//   if (writer.Key() != record.key) { writer.Apply(world, component); }
class TerrainSplineMeshWriter {
public:
    // origin은 담을 Actor의 root가 선 자리다(spline 좌표). 컴포넌트는 거기서 본 자리에 놓인다.
    TerrainSplineMeshWriter(const TerrainSplineNetwork& network,
                            const TerrainSplineMeshPlacement& placement,
                            const Vec3d& origin) noexcept
        : network_(network), placement_(placement), origin_(origin) {
    }

    // Apply가 넣는 모든 값의 해시다. 같으면 컴포넌트도 같다.
    ContentHash Key() const noexcept;

    // component에 값을 모두 넣는다. 점이면 StaticMeshComponent, segment면 SplineMeshComponent여야
    // 한다. 등록 전이나 뒤나 된다. 오류: 컴포넌트를 빌리지 못함, 받지 않는 값, 할당 실패. 실패하면
    // 앞의 값은 들어가 있을 수 있다.
    Result<void> Apply(World& world, ObjectHandle component) const noexcept;

private:
    // root에서 본 컴포넌트의 자리다.
    Transform Relative() const noexcept;

    const TerrainSplineNetwork& network_;
    const TerrainSplineMeshPlacement& placement_;
    Vec3d origin_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
