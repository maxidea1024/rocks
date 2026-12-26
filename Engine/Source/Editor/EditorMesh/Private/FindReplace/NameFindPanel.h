#pragma once

#include "NameFindState.h"
#include "NameReplacer.h"
#include "NameUse.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class ActionButton;
class StackPanel;
class SuggestionTextBox;
class TextComboBox;
class ToolBar;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class InspectorAssetEntryBox;
class NameFindList;

// Find/Replace 탭의 내용이다(Docs/Design/MeshEditor 17.12절 MX9h2 2–5, MX9h3 1): 위에서부터 도구
// 줄, 찾을 글과 바꿀 글, 결과 목록, 단추 줄이다. 보이는 동안 상태가 낡았으면 그 프레임의 배치에서
// 한 번 다시 찾는다. 화면에 놓일 때마다 찾는 칸에 초점을 둔다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto panel = SharedPtr<NameFindPanel>::TryMake(allocator, allocator);
//   auto ready = panel.Value()->Initialize({.state = state, .ui = rowUi, .replacer = replacer});
class NameFindPanel final : public ui::Element, public EnableSharedFromThis<NameFindPanel> {
    ROCKS_UI_ELEMENT(NameFindPanel, ui::Element)

public:
    struct Args {
        SharedPtr<NameFindState> state{};
        // 스켈레톤 칸의 재료다. kinds는 결과를 여는 데도 쓴다. 가리키는 것은 Disconnect까지 산다.
        InspectorRowUi ui{};
        // 찾은 이름을 바꾸고 지운다.
        SharedPtr<NameReplacer> replacer{};
        // 고치지 못한 것을 알릴 창이다. 없어도 된다.
        AssetEditorWindow* window = nullptr;
    };

    explicit NameFindPanel(Allocator& allocator) noexcept;
    ~NameFindPanel() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 상태와 에셋을 그만 쓴다. 요소가 더 살아 있어도 된다.
    void Disconnect() noexcept;

    // 종류와 찾을 글을 바꾸고 칸에 보인다. 결과는 다음 배치에서 바뀐다. 오류: 할당 실패, Disconnect
    // 뒤 NotReady.
    Result<void> Find(AnimationNameKind kind, StringView text) noexcept;
    // use의 이름을 쓰는 곳을 찾는다: 이름 전체가 같은 것만 찾고, 커브면 morph target과 머티리얼은
    // use가 켠 것만 찾는다. 오류는 Find와 같다.
    Result<void> FindUses(const NameUse& use) noexcept;
    // 종류만 바꾸고 칸에 보인다.
    void ShowKind(AnimationNameKind kind) noexcept;

    // 아래 단추 하나의 일이다.
    struct Action {
        bool remove = false;
        // 고른 에셋이 아니라 찾은 에셋 모두다.
        bool all = false;
    };

    // 단추를 누를 수 있는지다. 대상이 없거나, 바꾸는데 바꿀 글이 비거나 이름이 될 수 없으면
    // 거짓이다.
    bool CanRun(Action action) const noexcept;
    // 지금 찾은 이름을 바꾸거나 지운다. 고치지 못한 것은 알린다.
    void Run(Action action) noexcept;

    // 시험이 보는 부품이다.
    ui::ToolBar* Tools() const noexcept;
    ui::TextComboBox* KindCombo() const noexcept;
    InspectorAssetEntryBox* SkeletonBox() const noexcept;
    ui::SuggestionTextBox* FindBox() const noexcept;
    ui::SuggestionTextBox* ReplaceBox() const noexcept;
    NameFindList* List() const noexcept;
    ui::ActionButton* Button(Action action) const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

protected:
    // 다시 놓이면 다음 배치에서 초점을 다시 옮긴다.
    void OnUiHostServicesChanged() noexcept override;

private:
    // 글 칸 하나가 고치는 값이다.
    enum class Field : uint8 {
        Find,
        Replace
    };

    Result<void> BuildTools() noexcept;
    Result<SharedPtr<ui::Element>> MakeKindCombo() noexcept;
    Result<SharedPtr<ui::Element>> MakeSkeletonBox() noexcept;
    Result<SharedPtr<ui::SuggestionTextBox>> MakeTextBox(Field field) noexcept;
    Result<void> BuildButtons() noexcept;
    Result<void> BuildColumn() noexcept;
    // 낡았으면 다시 찾고 보인다.
    void UpdateResults() noexcept;
    Result<void> CollectAssets(Action action, Array<AssetId>& out) const noexcept;
    void Notify(const Result<NameReplaceOutcome>& done, bool remove) noexcept;

    void SetKind(AnimationNameKind kind) noexcept;
    // 두 칸의 글을 상태에 옮긴다. 화살표로 제안을 고르는 동안의 글은 알림이 없으므로 보이는 동안
    // 프레임마다 부른다.
    void ReadTextBoxes() noexcept;
    void Suggest(StringView text, Array<String>& out) noexcept;
    // 글 칸과 도구 줄을 지금 종류의 조건에 맞춘다.
    void ShowSettings() noexcept;
    // 스켈레톤 칸이 지금 고른 것을 보인다.
    void ShowSkeleton() noexcept;
    // 바꿀 글을 쓸 수 없으면 까닭을 칸에 보인다.
    void ShowReplaceProblem() noexcept;
    void RequestFocus() noexcept;

    Allocator& allocator_;
    Args args_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::ToolBar> tools_;
    // 도구 줄에 놓인 것이다. 넘침 메뉴의 것은 열 때마다 지금 값으로 만든다.
    SharedPtr<ui::TextComboBox> kindCombo_;
    SharedPtr<InspectorAssetEntryBox> skeletonBox_;
    // 넘침 메뉴에 마지막으로 만든 스켈레톤 칸이다.
    WeakPtr<InspectorAssetEntryBox> menuSkeletonBox_;
    SharedPtr<ui::SuggestionTextBox> findBox_;
    SharedPtr<ui::SuggestionTextBox> replaceBox_;
    SharedPtr<NameFindList> list_;
    SharedPtr<ui::StackPanel> buttonRow_;
    // ButtonIndex의 차례다.
    SharedPtr<ui::ActionButton> buttons_[4];
    SharedPtr<ui::UiTimer> focusTimer_;
    bool focusRequested_ = false;
    bool connected_ = false;
    // Run이 도는 동안이다. 진행 창이 화면을 그려도 다시 찾지 않는다.
    bool running_ = false;
};

} // namespace rocks::editor
