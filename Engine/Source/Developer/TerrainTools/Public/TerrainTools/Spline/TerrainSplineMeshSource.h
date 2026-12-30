#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

struct TerrainSplineMeshInfo;

// spline의 조작(TerrainSplineEdit)이 점 메시의 socket을 묻는 곳이다(Docs/Design/Terrain
// 8.13.3절). 메시는 에셋이라 TerrainTools가 직접 불러오지 않는다: 에디터가 에셋을 열어 답한다.
//
// 스레드: World의 게임 스레드에서만 불린다.
class TerrainSplineMeshSource {
public:
    // mesh의 값이다. 성공이면 null이 아니다. 포인터는 다음 Find까지만 유효하다. 오류(에셋이
    // 없음, 읽지 못함)면 부르는 쪽은 그 메시에 이어진 것을 고치지 않는다. mesh가 비어 있지 않을
    // 때만 부른다.
    virtual Result<const TerrainSplineMeshInfo*>
    Find(const SoftObjectRef<StaticMesh>& mesh) noexcept = 0;

protected:
    ~TerrainSplineMeshSource() = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
