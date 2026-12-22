#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Object/EditObjects.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class World;

// 주인 지형 편집을 열린 region에 전파한다(Docs/Design/Terrain 2.7절 TN2d6 — UE
// ALandscape::PostEditChangeProperty의 SynchronizeSharedProperties와 ULandscapeInfo::
// FixupProxiesTransform(true)). 편집 관찰자 콜백 안에서는 쓸 수 없으므로(EditObjects가 Busy다)
// 콜백에서 표시만 하고, 병합 처리기(TerrainEditorMerge)가 Transaction을 닫기 직전에 쓴다. 쓰기가
// 주인 편집과 같은 Transaction에 남아 undo 한 번에 함께 되돌아간다.
//
// 사용 예(처리기):
//   // OnAfterEdit — 진행 중이 아닌 편집에서 쓰인 주인마다
//   if (TerrainEditorPropagation::EditsSharedProperty(batch)) { propagation.MarkShared(owner); }
//   // OnTransactionClosing — 병합보다 먼저
//   propagation.Flush();
//
// 수명: world를 빌린다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorPropagation final {
public:
    explicit TerrainEditorPropagation(World& world) noexcept : world_(world) {
    }

    TerrainEditorPropagation(const TerrainEditorPropagation&) = delete;
    TerrainEditorPropagation& operator=(const TerrainEditorPropagation&) = delete;

    // batch에 공유 속성(TerrainSharedProperties)을 건드린 진행 중(Interactive)이 아닌 항목이
    // 있는지다. 항목 없는 묶음은 모든 필드로 본다. 지형 proxy를 편집한 묶음에만 뜻이 있다.
    static bool EditsSharedProperty(const EditBatch& batch) noexcept;

    // 주인 terrain의 공유 속성·transform을 region에 쓸 것으로 표시한다(같은 주인은 한 항목). 표시
    // 자리를 못 잡으면 Error 로그다(그 편집은 region에 가지 않는다 — 다시 등록할 때 맞는다).
    void MarkShared(ObjectHandle terrain) noexcept;
    void MarkTransform(ObjectHandle terrain) noexcept;

    // 표시가 남았는지다.
    bool Any() const noexcept {
        return !pending_.IsEmpty();
    }

    // 표시를 지운다(Transaction 취소·처리기 떼기).
    void Clear() noexcept {
        pending_.Clear();
    }

    // 표시한 주인마다 등록된 region 모두에 공유 속성(CopyTerrainSharedProperties), 이어서
    // transform(EditTerrainRegionTransforms)을 쓰고 표시를 모두 지운다. 편집 진입이 열려 있을 때
    // 부른다(부르는 쪽이 Transaction이나 기록 없는 구간을 연다). 없어진 주인과 지형 색인의 주인이
    // 아닌 Terrain은 건너뛴다. 실패와 일부 region 거부는 Error 로그이고 나머지를 이어 쓴다(다시
    // 하지 않는다 — 다음 주인 편집이나 다시 등록할 때 맞는다).
    void Flush() noexcept;

private:
    // 표시한 주인 하나다.
    struct PendingOwner {
        ObjectHandle terrain{};
        bool shared = false;
        bool transform = false;
    };

    // terrain의 항목이다(없으면 만든다 — 자리를 못 잡으면 Error 로그와 nullptr).
    PendingOwner* FindOrAdd(ObjectHandle terrain) noexcept;

    // 표시한 주인 하나를 쓴다.
    void FlushOwner(const PendingOwner& owner) noexcept;

    World& world_;
    Array<PendingOwner> pending_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
