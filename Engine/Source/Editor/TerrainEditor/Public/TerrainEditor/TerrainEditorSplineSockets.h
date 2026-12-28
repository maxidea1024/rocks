#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainSplineMeshSource;
class World;

// 점의 메시나 연결의 socket 이름이 바뀐 뒤 연결을 맞춘다(Docs/Design/Terrain 8.13.3절 — UE
// ULandscapeSplineControlPoint::PostEditChangeProperty의 AutoSetConnections(false)). 지금 메시에
// 없는 이름은 다시 고르고, 있는 이름은 적어 둔 socket의 자리와 회전을 메시의 지금 값으로 맞춘다.
//
// 편집 관찰자의 콜백 안에서는 쓸 수 없으므로 표시만 하고, 병합 처리기(TerrainEditorMerge)가
// Transaction을 닫기 직전에 쓴다. 그래서 메시와 함께 되돌아간다. 메시 에셋이 바뀐 것은 기록하지
// 않는 구간에서 쓴다. 표시는 TerrainEditorPropagation처럼 편집이 든 Transaction의 id와 함께 둔다.
//
// 사용 예(처리기):
//   sockets.Mark(point, history.OpenId());   // OnAfterEdit
//   sockets.FlushTransaction(id);            // OnTransactionClosing — spline 갱신보다 먼저
//   sockets.FlushAll();                      // Tick과 저장 전의 기록 없는 구간
//
// 수명: world와 meshes를 빌린다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorSplineSockets final {
public:
    TerrainEditorSplineSockets(World& world, TerrainSplineMeshSource& meshes) noexcept
        : world_(world), meshes_(meshes) {
    }

    TerrainEditorSplineSockets(const TerrainEditorSplineSockets&) = delete;
    TerrainEditorSplineSockets& operator=(const TerrainEditorSplineSockets&) = delete;

    // point(TerrainSplinePoint)에 이어진 연결을 맞출 것으로 표시한다. transaction은 편집이 든
    // Transaction의 id다(밖이면 0). null이면 아무것도 하지 않는다. 자리를 못 잡으면 Error 로그다.
    // 쓰는 동안(Flush) 이 처리가 스스로 바꾼 것은 표시하지 않는다.
    void Mark(ObjectHandle point, uint64 transaction) noexcept;

    // packages의 메시를 쓰는 점을 모두 Transaction 밖의 것으로 표시한다. packages가 비면 메시가
    // 있는 점 모두다.
    void MarkMeshesChanged(Span<const AssetId> packages) noexcept;

    // component(TerrainSplinesComponent)에서 메시가 있는 점을 모두 Transaction 밖의 것으로
    // 표시한다(undo로 되살아남). null이면 아무것도 하지 않는다.
    void MarkComponent(ObjectHandle component) noexcept;

    // 표시가 남았는지, 그중 transaction의 것이나 terrainGuid 지형의 것이 있는지다.
    bool Any() const noexcept {
        return !pending_.IsEmpty();
    }

    bool AnyOf(uint64 transaction) const noexcept;
    bool AnyIn(const Guid& terrainGuid) const noexcept;

    void Clear() noexcept {
        pending_.Clear();
    }

    // transaction의 표시를 지운다(취소 — 메시가 되돌아가 맞출 것이 없다).
    void ClearTransaction(uint64 transaction) noexcept;

    // 표시한 점의 연결을 맞추고 표시를 지운다. FlushTransaction은 닫는 Transaction의 것만,
    // FlushAll은 남은 것 모두다(열린 Transaction이 없을 때 — 기록 없는 구간). 없어진 점은
    // 건너뛰고, 메시를 읽지 못한 점은 그대로 둔다. 실패는 Error 로그고 나머지를 이어서 한다.
    void FlushTransaction(uint64 transaction) noexcept;
    void FlushAll() noexcept;

private:
    struct PendingPoint {
        ObjectHandle point;
        uint64 transaction = 0;
    };

    // component의 점 가운데 packages의 메시를 쓰는 것을 표시한다. packages가 비면 메시가 있는 점
    // 모두다.
    void MarkMeshes(ObjectHandle component, Span<const AssetId> packages) noexcept;

    // points를 지형마다 한 번에 맞춘다.
    void Flush(Array<ObjectHandle>& points) noexcept;
    void FlushTerrain(ObjectHandle terrain, Span<const ObjectHandle> points) noexcept;

    World& world_;
    TerrainSplineMeshSource& meshes_;
    Array<PendingPoint> pending_{TerrainAllocator()};
    bool isFlushing_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
