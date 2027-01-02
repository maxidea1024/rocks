#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <EditorBackend/WorldEditing/PlacedPrefabIssue.h>
#include <Object/AssetId.h>
#include <PrefabEditor/PrefabRebase.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class WorldDocument;

} // namespace rocks::editor

namespace rocks::editor::detail {

// prefab을 저장한 뒤 열린 레벨의 인스턴스를 새 원형에 맞춘다(Docs/Design/Prefab/
// 40-Pf10cPropagation.ko.md). 요청을 모았다가 World가 쉬는 프레임 앞에서 한 번에 하고, undo 기록과
// 선택을 새 객체로 잇는다.
//
// 저장하지 않은 prefab의 편집은 레벨로 퍼지지 않는다. 그런 prefab을 쓰는 인스턴스는 그대로 두었다가
// 그 prefab을 저장하거나 되돌리거나 닫으면 맞춘다. 지웠다가 undo로 되살린 인스턴스도 그사이 원형이
// 바뀌었으면 맞춘다.
//
// PrefabEditService가 쥔다. 편집 World의 소유 스레드 전용이다.
class PlacedPrefabRebase {
public:
    PlacedPrefabRebase(Allocator& allocator, PrefabLevelPlacements& placements,
                       PrefabPlacementSync& sync, WorldDocument& document,
                       const EditorPackageSet& packages) noexcept;
    PlacedPrefabRebase(const PlacedPrefabRebase&) = delete;
    PlacedPrefabRebase& operator=(const PlacedPrefabRebase&) = delete;

    // 다음에 쉴 때 모든 인스턴스를 본다. 여러 번 불러도 한 번이다.
    void Queue() noexcept {
        isQueued_ = true;
    }

    // 참인 동안 미룬다(Tryout이 편집 World를 쓰는 동안).
    void SetPaused(bool paused) noexcept {
        isPaused_ = paused;
    }

    // 지금 Tick이 할 일이 있는지다. 막혀 있으면 거짓이라 셸이 쉴 수 있다.
    bool IsReady() const noexcept;

    // 할 일이 있으면 맞춘다. World의 갱신과 hook 밖에서 부른다. readOnly면 레벨을 고칠 수 없으므로
    // 요청을 버린다.
    void Tick(bool readOnly) noexcept;

    // 마지막으로 맞추다가 실패한 인스턴스다.
    Span<const PlacedPrefabIssue> Issues() const noexcept {
        return issues_.View();
    }

private:
    bool HasRequest() const noexcept;

    // 막았던 prefab 가운데 이제 풀린 것이 있는지다.
    bool IsAnyReleased() const noexcept;

    static bool IsDirty(AssetId prefab, void* user) noexcept;

    void Run() noexcept;

    // 바뀐 객체로 기록과 선택을 잇는다. 잇지 못하면 기록을 비우고 선택에서 옛 객체를 뺀다.
    void Remap(Span<const PrefabRebaseResult> results) noexcept;

    void NoteResults(Span<const PrefabRebaseResult> results) noexcept;

    Allocator& allocator_;
    PrefabLevelPlacements& placements_;
    PrefabPlacementSync& sync_;
    WorldDocument& document_;
    const EditorPackageSet& packages_;
    // 저장하지 않아 막은 prefab이다.
    Array<AssetId> held_;
    Array<PlacedPrefabIssue> issues_;
    // 마지막으로 맞출 때의 PrefabWorld::RestoredInstances다.
    uint64 seenRestored_ = 0;
    bool isQueued_ = false;
    bool isPaused_ = false;
};

} // namespace rocks::editor::detail
