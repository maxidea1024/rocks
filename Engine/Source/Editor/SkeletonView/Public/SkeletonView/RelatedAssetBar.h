#pragma once

#include <SkeletonView/RelatedAssetFinder.h>
#include <SkeletonView/RelatedAssetKind.h>

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks {

class EditorPackageSet;
class TypeRegistry;

} // namespace rocks

namespace rocks::ui {

class CheckBox;
class ComboButton;
class HorizontalStack;
class MenuBuilder;
class TextShaper;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class RelatedAssetHistory;
class RelatedAssetSlotView;
class ShellAssetBrowsing;

// 줄이 쓰는 재료다. 모두 줄의 Release보다 오래 산다.
struct RelatedAssetBarArgs {
    EditorPackageSet* packages = nullptr;
    TypeRegistry* types = nullptr;
    AssetKindRegistry* kinds = nullptr;
    RelatedAssetHistory* history = nullptr;
    // 없어도 된다. 없으면 메뉴의 Show In Asset Browser가 꺼지고 고르는 목록이 없다.
    ShellAssetBrowsing* browsing = nullptr;
    SharedPtr<ui::TextShaper> shaper{};
    // 창의 에셋의 지금 값이다. 프레임마다 묻는다.
    Delegate<RelatedAssetSubject()> subject{};
};

// 창의 에셋과 같은 스켈레톤을 쓰는 에셋으로 바로 가는 단추 줄이다(Docs/Design/MeshEditor 20.4절 —
// UE SAssetFamilyShortcutBar). 종류마다 한 칸이고, 누르면 그 에셋의 창을 연다. 후보가 여럿이면
// 고르는 메뉴가 붙는다. 에셋 편집기 창의 툴바 오른쪽 끝(AssetEditorContent::toolBarEnd)에 둔다.
// 화면에 있는 동안 프레임마다 스스로 맞춘다. UI 스레드 전용이다.
//
// 사용 예(에셋 편집기의 창 공장):
//   auto bar = RelatedAssetBar::Make(allocator, {.packages = &session.Packages(),
//                                                .types = &session.Types(),
//                                                .kinds = details.kinds,
//                                                .history = &skeletons->RelatedAssets(),
//                                                .browsing = details.browsing,
//                                                .shaper = details.shaper,
//                                                .subject = Move(subject)});
//   content.toolBarEnd = SharedPtr<ui::Element>(bar.Value());
//   // 내용의 release에서:
//   bar->Release();
class ROCKS_SKELETONVIEW_API RelatedAssetBar final : public ui::Frame {
    ROCKS_UI_ELEMENT(RelatedAssetBar, ui::Frame)

public:
    // 줄을 만들고 처음 칸을 채운다. 창이 열린 것이므로 창의 에셋을 기록에 적는다. 오류: browsing
    // 말고 빠진 재료가 있으면 InvalidArgument, 요소 만들기의 오류.
    static Result<SharedPtr<RelatedAssetBar>> Make(Allocator& allocator,
                                                   RelatedAssetBarArgs&& args) noexcept;

    // Make를 쓴다.
    explicit RelatedAssetBar(Allocator& allocator) noexcept;
    ~RelatedAssetBar() noexcept override;

    // 색인, 기록, 창의 값, 저장 안 됨을 지금 값으로 맞춘다. 화면에 있으면 프레임마다 스스로 부른다.
    void Refresh() noexcept;

    // 재료를 놓는다. 그 뒤 누름과 갱신은 아무 일도 하지 않는다. 두 번 불러도 된다.
    void Release() noexcept;

    // kind 칸의 여는 단추다. 칸이 없으면 null이다(시험, self-test).
    ui::CheckBox* OpenButton(RelatedAssetKind kind) const noexcept;
    // kind 칸의 메뉴 단추다. 칸이 없거나 후보가 하나면 null이다.
    ui::ComboButton* MenuButton(RelatedAssetKind kind) const noexcept;
    // kind 칸에 저장 안 됨 표시가 보이는지다.
    bool ShowsUnsaved(RelatedAssetKind kind) const noexcept;

    // 화면에 처음 놓일 때 맞추는 프레임 타이머를 켠다.
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> Build(const SharedPtr<RelatedAssetBar>& self) noexcept;
    Result<void> AddSlotView(RelatedAssetKind kind,
                             const SharedPtr<RelatedAssetBar>& self) noexcept;
    void StartPolling() noexcept;
    const RelatedAssetSlotView* ShownView(RelatedAssetKind kind) const noexcept;
    const RelatedAssetSlot* FindSlot(RelatedAssetKind kind) const noexcept;
    void ShowSlots() noexcept;
    void ShowSlot(RelatedAssetSlotView& view) noexcept;
    TypeId TypeOf(AssetId asset) const noexcept;
    void OpenShown(RelatedAssetKind kind) noexcept;
    void Open(AssetId asset) noexcept;
    Result<SharedPtr<ui::Element>> MakeMenu(RelatedAssetKind kind) noexcept;
    Result<void> AddPicker(ui::MenuBuilder& menu, RelatedAssetKind kind, AssetId shown) noexcept;
    void ShowInBrowser(AssetId asset) const noexcept;

    Allocator& allocator_;
    RelatedAssetBarArgs args_;
    WeakPtr<RelatedAssetBar> self_;
    UniquePtr<RelatedAssetFinder> finder_;
    SharedPtr<ui::HorizontalStack> row_;
    // 종류의 차례다.
    Array<UniquePtr<RelatedAssetSlotView>> views_;
    SharedPtr<ui::UiTimer> poll_;
    // 칸에 보인 재료다. 이름과 열 수 있는지는 후보가 그대로여도 바뀐다.
    RelatedAssetSubject subject_;
    uint64 indexRevision_ = 0;
    uint64 kindsRevision_ = 0;
    bool hasShown_ = false;
    bool released_ = false;
};

} // namespace rocks::editor
