#pragma once

#include "../Prefab/MakePrefabFlow.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::ui {

class CommandList;
class Element;
class MenuBuilder;
class MessageDialog;

} // namespace rocks::ui

namespace rocks::editor {

class EditorWorldSource;
struct LevelEditorMenuContext;

// 고른 Actor의 문맥 메뉴다(Docs/Design/RocksStrata 36.3절 19·20, 42.13절 — UE
// FLevelEditorContextMenu의 Asset Options와 Actor Options). Outliner와 레벨 viewport가 같은 묶음을
// 보인다. 대상은 source가 보이는 World의 문서 선택이다.
//
// 사용 예(패널):
//   actorMenu_.Initialize({.owner = this, .source = &worldSource_, .context = &menuContext_,
//                          .closeMenu = ...});
//   auto mapped = actorMenu_.Map(*levelList);          // Detach·Browse·Edit
//   actorMenu_.SetCommands(editList, levelList);
//   actorMenu_.FillActorOptions(menu);                 // 메뉴를 열 때
//
// 수명: Args가 가리키는 것과 명령 목록은 이 객체보다 오래 산다. 이 객체는 Map한 목록과 채운
// 메뉴보다 오래 산다. 소멸자가 묻고 있는 창을 닫는다. 게임 스레드 전용이다.
class LevelActorMenu final {
public:
    struct Args {
        // 대화상자를 띄울 창의 요소다.
        const ui::Element* owner = nullptr;
        EditorWorldSource* source = nullptr;
        // 에셋·종류·글자 재료다. 부를 때마다 읽는다.
        const LevelEditorMenuContext* context = nullptr;
        // 열린 메뉴 전체를 닫는다(Attach To에서 부모를 고른 뒤).
        Delegate<void()> closeMenu{};
    };

    explicit LevelActorMenu(Allocator& allocator) noexcept;
    ~LevelActorMenu() noexcept;

    LevelActorMenu(const LevelActorMenu&) = delete;
    LevelActorMenu& operator=(const LevelActorMenu&) = delete;

    // Args의 포인터 셋은 비우면 안 된다(계약).
    void Initialize(Args&& args) noexcept;
    // "LevelEditor" 셋의 Detach·Browse to Asset(s)·Edit Asset(s)를 list에 잇는다. 오류는
    // ui::CommandList::Map의 것이다.
    Result<void> Map(ui::CommandList& list) noexcept;
    // 메뉴 항목이 쓰는 목록이다: edits는 셸 Generic 셋, level은 "LevelEditor" 셋. null이면 그
    // 항목이 빠진다.
    void SetCommands(const ui::CommandList* edits, const ui::CommandList* level) noexcept {
        edits_ = edits;
        commands_ = level;
    }

    // 문서 선택 가운데 대상 레벨 Actor로 out을 덮어쓴다(할당 실패면 거짓, Warning).
    bool SelectedActors(Array<ObjectHandle>& out) const noexcept;
    // Asset Options 묶음이다. 고른 Actor가 색인에 있는 에셋을 참조할 때만 항목이 있다.
    void FillAssetOptions(ui::MenuBuilder& menu) noexcept;
    // Actor Options 묶음이다. 고른 Actor가 없으면 비어 있다.
    void FillActorOptions(ui::MenuBuilder& menu) noexcept;
    // Duplicate·Delete·Rename의 Edit 하위 메뉴다. 목록에 없는 명령은 빠진다.
    void AddEditMenu(ui::MenuBuilder& menu) noexcept;

    // 여러 에셋을 열지 묻고 있는 대화상자다(없으면 null — self-check가 대답한다).
    const SharedPtr<ui::MessageDialog>& EditConfirm() const noexcept {
        return editConfirm_;
    }

    // 묻고 있는 대화상자를 대답 없이 닫는다.
    void CloseEditConfirm() noexcept;

private:
    // Level 하위 메뉴다(UE LevelSubMenu). 고른 Actor로 prefab을 만드는 항목이 있다.
    Result<void> FillLevel(ui::MenuBuilder& menu) noexcept;
    bool CanMakePrefab() const noexcept;
    void MakePrefabFromSelection() noexcept;

    // 대화상자 콜백의 수명 마커다(먼저 놓으면 닫힘 처리가 이 객체를 부르지 않는다).
    struct EditConfirmToken {};

    // Visibility 하위 메뉴다(44.4.2절 5 — UE FillElementVisibilityMenu: Selection·World 두 묶음).
    Result<void> FillVisibility(ui::MenuBuilder& menu) noexcept;
    // Attach To 하위 메뉴다("None" 행·Actor 선택기). 고른 Actor가 없으면 NotFound다.
    Result<void> FillAttachTo(ui::MenuBuilder& menu) noexcept;
    // 레벨 구조를 바꿀 수 있는지다(OutlinerEditTarget::AllowsStructure).
    bool AllowsStructure() const noexcept;
    bool CanDetach() const noexcept;
    void DetachSelection() noexcept;
    void AttachSelectionTo(ObjectHandle parent) noexcept;
    // 고른 Actor가 참조하는 에셋 가운데 색인에 있는 것이다(재료가 없으면 Warning 한 번, 모으기·
    // 할당 실패면 Warning, 둘 다 거짓·빈 out).
    bool IndexedReferences(Array<AssetId>& out) const noexcept;
    bool CanBrowseToAssets() const noexcept;
    void BrowseToAssets() noexcept;
    bool CanEditAssets() const noexcept;
    // confirm이면 여럿일 때 먼저 묻는다(Ctrl+E — UE bConfirmMultiple).
    void EditAssets(bool confirm) noexcept;
    // assets를 차례로 연다(열 수 없는 종류는 Info, 실패는 Warning).
    void OpenAssets(Span<const AssetId> assets) noexcept;
    void ConfirmEditAssets() noexcept;
    void HandleEditConfirmed(bool yes) noexcept;

    Allocator& allocator_;
    Args args_;
    const ui::CommandList* edits_ = nullptr;
    const ui::CommandList* commands_ = nullptr;
    SharedPtr<ui::MessageDialog> editConfirm_;
    SharedPtr<EditConfirmToken> editConfirmToken_;
    MakePrefabFlow makePrefab_;
    // 재료(에셋 세션·브라우징·종류 등록부)가 없다는 Warning을 남겼다.
    mutable bool assetServicesWarned_ = false;
    // 참조 모으기 실패를 알린 문서 revision이다(같은 실패를 메뉴마다 되풀이하지 않는다).
    mutable bool referencesFailureWarned_ = false;
    mutable uint64 referencesFailureRevision_ = 0;
};

} // namespace rocks::editor
