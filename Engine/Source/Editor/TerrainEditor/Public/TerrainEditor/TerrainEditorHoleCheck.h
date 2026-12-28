#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/HashSet.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/EditObjects.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditObservers;
class TerrainHoleMaterialSource;
class World;

namespace editor {
class TransactionHistory;
} // namespace editor

// 구멍을 칠했지만 뚫리지 않는 지형 component를 찾는다(Docs/Design/Terrain 14.7.4절 TN5f2, UE
// ULandscapeComponent::GetCombinationMaterial의 알림, LandscapeEdit.cpp:589–607). 구멍 머티리얼이
// 없고 지형 머티리얼이 엔진 기본(비어 있음 포함)이거나 그 자식인 Opaque 머티리얼이면 구멍이 보이지
// 않는다. 이 객체는 화면을 모른다. Tick이 참이면 부르는 쪽이 사용자에게 알린다.
//
// 보는 때: 처음 Tick, 지형 proxy나 component의 편집·취소·undo 뒤, 렌더 자료를 처리한 뒤(칠하기·
// 레벨 열기·component 추가), 머티리얼 에셋이 바뀐 뒤(ReserveCheck)의 Tick이다. 끄는 중이거나
// Transaction이 열려 있으면 닫힌 뒤로 미룬다.
//
// 사용 예(편집 World 서비스):
//   TerrainEditorHoleCheck holes(world, history, materials);
//   if (auto attached = holes.Attach(); !attached) { return attached; }
//   merge.Tick();
//   if (holes.Tick(merge.RenderProcessCount())) { ShowNotice(); }
//   holes.Detach();
//
// 수명: world·history·materials를 빌리고 그보다 먼저 Detach하거나 부순다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorHoleCheck final : public EditObserver {
public:
    TerrainEditorHoleCheck(World& world, const editor::TransactionHistory& history,
                           TerrainHoleMaterialSource& materials) noexcept;
    ~TerrainEditorHoleCheck();

    TerrainEditorHoleCheck(const TerrainEditorHoleCheck&) = delete;
    TerrainEditorHoleCheck& operator=(const TerrainEditorHoleCheck&) = delete;

    // World의 편집 관찰자 목록에 단다. 오류: 이미 달았으면 InvalidArgument, 목록이 없으면 NotFound,
    // 할당 실패(모두 Error 로그).
    Result<void> Attach() noexcept;

    // 떼고 찾아 둔 것을 잊는다. 달지 않았으면 아무것도 하지 않는다.
    void Detach() noexcept;

    // 다음 Tick이 다시 보게 한다(에셋이 바뀐 알림).
    void ReserveCheck() noexcept {
        changed_ = true;
    }

    // 볼 것이 있으면 모든 지형을 다시 보고, 구멍이 보이지 않는 component가 새로 생겼으면 참이다.
    // renderProcessCount는 TerrainEditorMerge::RenderProcessCount다. 읽지 못한 머티리얼은 보이는
    // 것으로 두고 읽지 못하게 된 때 한 번 Warning을 남긴다. 목록을 만들지 못하면 Error를 남기고
    // 앞의 결과를 그대로 둔다.
    bool Tick(uint64 renderProcessCount) noexcept;

    // 마지막으로 보았을 때 구멍이 보이지 않던 component 수다.
    usize InvisibleCount() const noexcept {
        return found_.invisible.Count();
    }

    // EditObserver다. OnBeforeEdit는 아무것도 하지 않는다.
    void OnBeforeEdit(const EditBatch& batch) noexcept override;
    void OnAfterEdit(const EditBatch& batch) noexcept override;
    void OnEditCancelled(const EditBatch& batch) noexcept override;
    void OnUndoApplied(const EditBatch& batch) noexcept override;

private:
    using ComponentSet = HashSet<ObjectHandle>;
    using MaterialSet = HashSet<AssetId, SeededHash<AssetId>>;

    // batch에 지형 proxy나 component가 있으면 다시 볼 것으로 둔다.
    void NoteEdit(const EditBatch& batch) noexcept;

    // 한 번 본 결과다.
    struct Findings {
        // 구멍이 보이지 않는 component다.
        ComponentSet invisible;
        // 조합을 만들지 못해 보지 못한 component다.
        ComponentSet unchecked;
        // 읽지 못한 머티리얼이다.
        MaterialSet unreadable;

        Findings() noexcept;
        void Clear() noexcept;
    };

    // 지금 상태를 found에 모은다. 앞 결과(found_)에 없던 문제만 Warning을 남긴다. component나
    // 머티리얼 하나의 실패는 그것만 빼고 이어 가며, 할당 실패만 전체의 실패다.
    Result<void> Collect(Findings& found) noexcept;

    World& world_;
    const editor::TransactionHistory& history_;
    TerrainHoleMaterialSource& materials_;
    EditObservers* observers_ = nullptr;
    Findings found_;
    // 마지막으로 본 렌더 자료 처리 번호다.
    uint64 checkedRenderCount_ = 0;
    bool changed_ = true;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
