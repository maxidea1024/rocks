#pragma once

#include "AnimationSlotEdit.h"
#include "AnimationSlotEditKind.h"
#include "AnimationSlotEdits.h"
#include "AnimationSlotUses.h"

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Dialogs/EditorQuestion.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <ToolElements/Dialogs/AppReturnType.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class CommandList;
class MenuBuilder;
class SearchBox;
class StackPanel;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationSlotTree;
class AnimationSlotUseList;
class AssetEditorWindow;
class AssetKindRegistry;
class EditorCommands;
class TransactionHistory;
struct AnimationSlotTreeItem;

// 탭의 제목이다. 이 탭을 여는 메뉴와 단추의 툴팁도 함께 쓴다.
inline constexpr TextLiteral AnimationSlotManagerTitle =
    Loc("AnimationSlots.Title", "Slot Manager");
inline constexpr TextLiteral AnimationSlotManagerOpenToolTip =
    Loc("AnimationSlots.OpenToolTip",
        "Opens the Slot Manager to edit the slots and slot groups of the skeleton.");

// Slot Manager 탭의 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct AnimationSlotManagerArgs {
    EditorPackageSet* packages = nullptr;
    // 스켈레톤을 고친 기록이 들어갈 곳이다. 에셋 문서가 함께 쓰는 기록이다.
    TransactionHistory* history = nullptr;
    // 저장과 알림을 맡는 창이다.
    AssetEditorWindow* window = nullptr;
    // 쓰는 에셋의 종류 이름과 열기다. 없으면 이름이 비고 열 수 없다.
    AssetKindRegistry* kinds = nullptr;
    // F2와 Delete의 단축키다. 없으면 메뉴로만 한다.
    const EditorCommands* shell = nullptr;
    // 글자 칸의 클립보드다.
    ui::Platform platform{};
};

// 스켈레톤의 슬롯과 슬롯 그룹을 고치는 탭의 내용이다(Docs/Design/AnimationComposition
// 13.17.6–13.17.8절 — UE SSkeletonSlotNames). 도구 막대, 찾기 칸, 나무가 있고, 쓰고 있는 슬롯을
// 없애려 하면 아래에 그것을 쓰는 에셋의 목록을 연다. 컴포지션 창과 애니메이션 그래프 창이 하나씩
// 갖는다. UI 스레드 전용이다.
//
// 사용 예(창):
//   auto slots = SharedPtr<AnimationSlotManagerPanel>::TryMake(allocator, allocator, shaper);
//   if (auto started = slots.Value()->Start({.packages = &packages, ...}); !started) { ... }
//   slots.Value()->SetSkeleton(edits.Skeleton());   // 프레임마다. 같으면 아무 일도 하지 않는다
//   slots.Value()->Update();                        // 프레임마다
//   slots.Value()->Stop();                          // 창을 놓을 때. 요소는 탭이 더 쥔다
class AnimationSlotManagerPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationSlotManagerPanel, ui::Element)

public:
    // 시험이 대화상자 대신 물음을 받는다.
    using QuestionHook = Delegate<void(const Text&, EditorQuestion::Answer&&)>;

    AnimationSlotManagerPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AnimationSlotManagerPanel() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 부품과 할당의 오류.
    Result<void> Start(const AnimationSlotManagerArgs& args) noexcept;
    // 떠 있는 물음과 이름 칸을 답 없이 닫고 재료를 놓는다. 그 뒤 조작은 아무것도 하지 않는다.
    void Stop() noexcept;

    // 보일 스켈레톤이다. null이면 까닭을 글로 보인다. 다른 것으로 바뀌면 물음과 목록을 닫는다.
    void SetSkeleton(ObjectHandle skeleton) noexcept;
    // 스켈레톤을 따라가고, 밀린 물음을 연다.
    void Update() noexcept;
    // 다음 프레임에 열 물음이 있는지다. 탭이 화면에 없으면 거짓이다.
    bool NeedsUpdate() const noexcept;
    // 슬롯을 고르고 보이게 한다. 찾기 칸에 가려졌으면 그 글을 지운다. 없는 슬롯이면 아무 일도 하지
    // 않는다.
    void SelectSlot(Name slot) noexcept;
    void SetQuestionHook(QuestionHook&& hook) noexcept;

    AnimationSlotEdits& Edits() noexcept {
        return edits_;
    }

    AnimationSlotTree* Tree() const noexcept {
        return tree_.Get();
    }

    AnimationSlotUseList* Uses() const noexcept {
        return uses_.Get();
    }

    ui::SearchBox* Search() const noexcept {
        return search_.Get();
    }

    // 셸이 없으면 null이다.
    const ui::CommandList* Commands() const noexcept {
        return commands_.Get();
    }

    // 나무 대신 보이는 글이다. 나무가 보이면 숨어 있다.
    ui::TextLabel* Hint() const noexcept {
        return hint_.Get();
    }

    // ---- 명령. 할 수 없으면 아무 일도 하지 않는다 ----

    void Save() noexcept;
    bool CanSave() const noexcept;
    // 이름 칸을 연다.
    void AskNewSlot() noexcept;
    void AskNewGroup() noexcept;
    void AskRename() noexcept;
    bool CanRename() const noexcept;
    // 고른 슬롯이나 그룹을 지운다. 쓰이는 슬롯이 있으면 목록을 열고, 물을 것이 있으면 먼저 묻는다.
    void RemoveSelected() noexcept;
    bool CanRemove() const noexcept;
    // 고른 슬롯을 group번째 그룹 name으로 옮긴다. 그 사이 그룹이 달라졌으면 옮기지 않고 알린다.
    void MoveSelected(uint32 group, Name name) noexcept;
    bool CanEdit() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

private:
    // 물음이 열린 동안 기다리는 편집이다.
    struct Asked {
        explicit Asked(Allocator& allocator) noexcept : uses(allocator) {
        }

        Optional<AnimationSlotEdit> edit;
        AnimationSlotUses uses;
        Text question;
        // 물음이 아직 뜨지 않았다. 이름 칸이나 메뉴가 닫힌 다음 프레임에 연다.
        bool waits = false;
    };

    // ---- 화면(AnimationSlotManagerPanel.cpp) ----

    Result<void> BuildLayout() noexcept;
    Result<void> BuildTree() noexcept;
    Result<void> BuildUses() noexcept;
    Result<SharedPtr<ui::Element>> MakeToolBar() noexcept;
    // 나무와 쓰는 곳의 목록을 지금 초안에 맞추고, 밖에서 없어진 슬롯을 알린다. 고치기 전에도
    // 부른다.
    void SyncTree() noexcept;
    void ShowHint() noexcept;
    void Filter(StringView text) noexcept;
    void ShowItem(Name name, bool isGroup) noexcept;
    // 다른 곳에서 바뀌어 쓰이는 슬롯이 없어졌으면 알린다.
    void NoticeLoss() noexcept;

    // ---- 편집(AnimationSlotManagerPanelEdit.cpp) ----

    Result<void> BuildCommands() noexcept;
    Text DescribeRemove() const noexcept;
    Result<SharedPtr<ui::Element>> MakePopup() noexcept;
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeNamePopup() noexcept;
    void FillGroups(ui::MenuBuilder& menu) noexcept;
    void OpenMenu(Vec2 place, uint32 user) noexcept;
    void OpenName(const AnimationSlotEdit& edit) noexcept;
    // 이름 칸의 글로 할 편집이다. 오류: 쓸 수 없는 이름 InvalidArgument.
    Result<AnimationSlotEdit> NamedEdit(StringView typed) const noexcept;
    bool KeepsName(StringView typed) const noexcept;
    Text NameProblem(StringView typed) noexcept;
    void CommitName(StringView typed) noexcept;

    // 확인하고 막거나 묻거나 바로 한다.
    void Request(const AnimationSlotEdit& edit) noexcept;
    // accepted는 사용자가 그대로 하라고 답한 결과다. 지금 결과가 그것과 같으면 묻지 않는다.
    void Decide(const AnimationSlotEdit& edit, const AnimationSlotUses* accepted) noexcept;
    void Commit(const AnimationSlotEdit& edit) noexcept;
    void AskPending() noexcept;
    void OnAnswer(ui::AppReturnType answer) noexcept;
    void CancelQuestion() noexcept;

    // ---- 쓰는 곳의 목록(AnimationSlotManagerPanelUses.cpp) ----

    void ShowUsers(const AnimationSlotEdit& edit, const AnimationSlotUses& uses) noexcept;
    // 막힌 편집을 다시 확인해 목록만 바꾼다. 확인하지 못했으면 알리고 거짓이다.
    bool RefreshUsers() noexcept;
    // 막힌 편집의 대상이 없어졌으면 목록을 닫는다.
    void CheckBlocked() noexcept;
    void CloseUsers() noexcept;
    void SaveUsers() noexcept;
    void Retry() noexcept;
    void OpenAsset(AssetId asset, TypeId type) noexcept;
    bool CanSaveAsset(AssetId asset) const noexcept;

    void Notify(const Text& title, const Text& detail, bool isFailure) noexcept;
    void NotifyProblem(ErrorCode error) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    AnimationSlotManagerArgs args_{};
    AnimationSlotEdits edits_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<AnimationSlotTree> tree_;
    SharedPtr<ui::TextLabel> hint_;
    SharedPtr<AnimationSlotUseList> uses_;
    SharedPtr<ui::CommandList> commands_;
    // 나무가 보이는 초안의 번호다.
    uint64 shown_ = 0;
    // 이름 칸이 하는 편집이다. 없으면 메뉴를 연다.
    Optional<AnimationSlotEdit> naming_;
    Optional<AnimationSlotEdit> blocked_;
    Asked asked_;
    EditorQuestion question_;
    QuestionHook hook_;
    bool isStarted_ = false;
    // 지난 Update 때 탭이 화면에 있었는지다.
    bool wasVisible_ = false;
};

} // namespace rocks::editor
