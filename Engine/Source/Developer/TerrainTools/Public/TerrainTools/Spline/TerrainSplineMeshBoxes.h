#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/SoftObjectRef.h>
#include <World/SceneComponent.h>

namespace rocks {

// 메시를 길이에 맞춰 놓는 계산(PlanTerrainSplineMeshes)이 메시의 상자를 묻는 곳이다(Docs/Design/
// Terrain 8.13.4절). World에서는 TerrainSplineWorldMeshBoxes가 답하고, 에셋을 읽는 World가
// 없는 도구에서는 TerrainPackageSplineMeshBoxes가 에디터 패키지로 답한다. 시험은 값을 정해 준다.
//
// 스레드: World의 게임 스레드에서만 불린다.
class TerrainSplineMeshBoxes {
public:
    // mesh의 에셋 bounds 확장을 더하지 않은 상자다(StaticMeshLoadInfo::sourceBounds). mesh가 비어
    // 있지 않을 때만 부른다. 오류: 아직 읽는 중이면 NotReady, 그 밖은 읽지 못한 까닭이다.
    virtual Result<ComponentBounds> Find(const SoftObjectRef<StaticMesh>& mesh) noexcept = 0;

    // 아래 넷은 나중에 답하거나 답이 바뀌는 곳이 바꾼다. 기본은 늘 바로 답하는 곳의 것이다.

    // NotReady였던 메시를 다 읽었거나 실패할 때마다 오른다. 달라졌으면 다시 묻는다.
    virtual uint64 ReadySerial() const noexcept {
        return 0;
    }

    // 켜면 Find가 다 읽을 때까지 기다린다(저장 전, 도구 명령). 기다릴 수 없는 자리면 NotReady다.
    virtual void SetBlocking(bool isBlocking) noexcept {
        (void)isBlocking;
    }

    // 메시 에셋이 바뀌었다. 적어 둔 답 가운데 packages의 것을 버린다(비면 모두). 버린 것이 있으면
    // 참이다: 그 메시를 쓰는 지형을 다시 계산한다.
    virtual bool PackagesChanged(Span<const AssetId> packages) noexcept {
        (void)packages;
        return false;
    }

    // 읽지 못한 메시를 다음 Find가 다시 읽게 한다.
    virtual void Retry() noexcept {
    }

protected:
    ~TerrainSplineMeshBoxes() = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
