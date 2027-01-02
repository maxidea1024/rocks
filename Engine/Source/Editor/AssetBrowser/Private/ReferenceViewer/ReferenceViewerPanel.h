#pragma once

#include "ReferenceViewerModel.h"
#include "ReferenceViewerRowLook.h"
#include "ReferenceViewerSide.h"

#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class ComboButton;
class Frame;
class MenuAnchor;
class Splitter;
class TextLabel;
class TextShaper;
class TreeView;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class EditorAssetSession;
class EditorNotifications;
class ReferenceViewerTreeSource;
class ShellAssetBrowsing;
struct PanelSelfCheckContext;

// Reference Viewer 패널 내용이다(Docs/Design/RocksStrata 33.14절 4 — UE SReferenceViewer를 두
// 트리로): 윗줄에 뿌리 이름("{Count} assets")과 Filters 콤보, 본문 왼쪽 Referencers·오른쪽
// Dependencies 트리(가운데 나눔), 뿌리가 없으면 가운데 안내다. 두 번 누르기는 에셋을 뿌리로(More는
// 폭 늘리기), Enter는 종류로 열기, 오른쪽 누름은 행 메뉴(Edit...·Browse to Asset·Make Root)다.
// 배치 때 색인 Revision이 바뀌었으면 모델을 다시 만든다. 색인·셰이퍼·종류 등록부·브라우저 연결은
// 패널보다 오래 산다. UI 스레드 전용이다.
//
// 사용 예(AssetBrowser 모듈 패널 내용 함수):
//   auto panel = SharedPtr<ReferenceViewerPanel>::TryMake(allocator, allocator, index, shaper);
//   panel.Value()->SetKinds(context.kinds);
//   panel.Value()->SetBrowsing(context.assetBrowsing);
//   if (auto ready = panel.Value()->Initialize(); !ready) { ... }
//   const AssetId roots[] = {hero};
//   (void)panel.Value()->SetRoots(roots);
class ReferenceViewerPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(ReferenceViewerPanel, ui::Element)

public:
    ReferenceViewerPanel(Allocator& allocator, const AssetIndex& index,
                         SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ReferenceViewerPanel() noexcept override;

    // 종류 등록부(아이콘·색·열기)와 셸 에셋 브라우저 연결(Browse to Asset)이다. 없어도 된다(그때
    // 일반 아이콘, 해당 메뉴 항목이 꺼진다).
    void SetKinds(AssetKindRegistry* kinds) noexcept {
        kinds_ = kinds;
    }

    void SetBrowsing(ShellAssetBrowsing* browsing) noexcept {
        browsing_ = browsing;
    }

    // 편집기가 없는 에셋을 열 때의 알림과 Edit 항목의 툴팁에 쓴다(둘 다 이 패널보다 오래 산다).
    // 주지 않으면 로그만 남는다.
    void SetMissingEditorReport(EditorAssetSession* session,
                                EditorNotifications* notifications) noexcept {
        session_ = session;
        notifications_ = notifications;
    }

    // 뿌리가 바뀔 때(SetRoots 성공 — 패널 안 Make Root·두 번 누르기 포함) 새 뿌리로 부른다. 모듈이
    // 닫았다 다시 열 때 보일 마지막 뿌리를 기억한다(span은 부르는 동안만 유효).
    void SetOnRootsChanged(Delegate<void(Span<const AssetId>)>&& callback) noexcept {
        rootsChanged_ = Move(callback);
    }

    // 부품을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // 뿌리를 바꾼다(고른 순서, 빈 목록이면 안내를 보인다 — 펼침은 처음 깊이 1). 오류: Initialize 전
    // NotReady, 모델 오류(할당 실패 — 빈 트리).
    Result<void> SetRoots(Span<const AssetId> roots) noexcept;

    const ReferenceViewerModel& Model() const noexcept {
        return model_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    // 행의 아이콘·색, 이름 글, 이음 종류 글이다(행이 묶을 때 부른다).
    ReferenceViewerRowLook LookOf(const ReferenceViewerRow& row) const noexcept;
    Text NameText(const ReferenceViewerRow& row) const noexcept;
    Text KindsText(uint32 edgeKinds) const noexcept;

    // 한 쪽 트리다(Initialize 전이면 null).
    ui::TreeView* Tree(ReferenceViewerSide side) const noexcept;
    // 뿌리가 없어 가운데 안내를 보이는지다.
    bool ShowsEmptyHint() const noexcept;

    // 셸 self-test 검사다(33.14절 5): 엔진 머티리얼을 ShowReferences로 열어 뿌리 행이 그려졌는지
    // 보고 ReferenceViewer.ppm에 쓴다. Filters·행 메뉴가 지어지는지 본다. 실패마다 Error.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    Result<void> BuildBar() noexcept;
    Result<void> BuildBody() noexcept;
    Result<SharedPtr<ui::VerticalStack>> BuildColumn(ReferenceViewerSide side,
                                                     const Text& title) noexcept;
    // 모델이 바뀐 뒤 트리 펼침·선택과 윗줄·안내를 맞춘다(모델 키가 바뀌었다).
    void SyncView() noexcept;
    void UpdateRootLabel() noexcept;
    void OnExpansion(uint64 key, bool expanded) noexcept;
    void OnSelection(ReferenceViewerSide side) noexcept;
    // 행을 쓴다(More는 폭 늘리기, 에셋은 open이면 종류로 열기 아니면 뿌리로).
    void Activate(uint64 key, bool open) noexcept;
    // 행 동작은 에셋 id로 한다 — 메뉴가 열린 동안 모델을 다시 만들면 행 키가 다른 마디를 가리킬
    // 수 있다(동작할 때 색인에서 다시 찾는다).
    void MakeRoot(AssetId asset) noexcept;
    void OpenAsset(AssetId asset) noexcept;
    bool CanOpenAsset(AssetId asset) const noexcept;
    // Edit 항목의 툴팁이다. 열 수 있으면 비었고, 편집기가 없으면 그 까닭이다.
    Text EditToolTip(AssetId asset) noexcept;
    void ToggleKind(uint32 bit) noexcept;
    Result<SharedPtr<ui::Element>> MakeFiltersMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeRowMenu() noexcept;
    // window 좌표 아래 행 키와 그 쪽이다(없으면 ReferenceViewerNoKey).
    uint64 RowKeyAt(Vec2 window, ReferenceViewerSide& side) const noexcept;

    Allocator& allocator_;
    const AssetIndex& index_;
    SharedPtr<ui::TextShaper> shaper_;
    AssetKindRegistry* kinds_ = nullptr;
    EditorAssetSession* session_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    Delegate<void(Span<const AssetId>)> rootsChanged_;
    ShellAssetBrowsing* browsing_ = nullptr;
    ReferenceViewerModel model_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::TextLabel> rootLabel_;
    SharedPtr<ui::ComboButton> filters_;
    SharedPtr<ui::Splitter> body_;
    SharedPtr<ui::Frame> empty_;
    SharedPtr<ui::MenuAnchor> rowMenu_;
    SharedPtr<ReferenceViewerTreeSource> sources_[ReferenceViewerSideCount];
    SharedPtr<ui::TreeView> trees_[ReferenceViewerSideCount];
    ReferenceViewerSide activeSide_ = ReferenceViewerSide::Dependencies;
    uint64 menuKey_ = ReferenceViewerNoKey;
    // 트리 펼침을 모델에 맞추는 중이다(그 알림은 모델로 보내지 않는다).
    bool syncing_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
