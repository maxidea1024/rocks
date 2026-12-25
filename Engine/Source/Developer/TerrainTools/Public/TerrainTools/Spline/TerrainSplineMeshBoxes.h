#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/SoftObjectRef.h>
#include <World/SceneComponent.h>

namespace rocks {

// 메시를 길이에 맞춰 놓는 계산(PlanTerrainSplineMeshes)이 메시의 상자를 묻는 곳이다(Docs/Design/
// Terrain 8.13.4절). World에서는 TerrainSplineWorldMeshBoxes가 답하고, 시험은 값을 정해 준다.
//
// 스레드: World의 게임 스레드에서만 불린다.
class TerrainSplineMeshBoxes {
public:
    // mesh의 에셋 bounds 확장을 더하지 않은 상자다(StaticMeshLoadInfo::sourceBounds). mesh가 비어
    // 있지 않을 때만 부른다. 오류: 아직 읽는 중이면 NotReady, 그 밖은 읽지 못한 까닭이다.
    virtual Result<ComponentBounds> Find(const SoftObjectRef<StaticMesh>& mesh) noexcept = 0;

protected:
    ~TerrainSplineMeshBoxes() = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
