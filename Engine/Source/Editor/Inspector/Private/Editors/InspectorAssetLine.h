#pragma once

#include "InspectorAssetMenu.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/DragDrop/EditorDropHint.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class Button;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class InspectorAssetCombo;
class InspectorAssetThumbnail;

// 에셋 칸이다(Docs/Design/RocksStrata 33.13절 5·52.4절 10 — UE SPropertyEditorAsset의 에셋 모양:
// 썸네일, 메뉴 콤보, Use Selected Asset, Browse to Asset). 필드 행 값 칸과 공개 에셋 칸(29장
// ST6d5)이 같이 쓴다. 썸네일 서비스가 있으면 왼쪽이 썸네일이고 단추는 콤보 아래 줄이다. 없으면
// 콤보와 단추가 한 줄이다. Asset Browser에서 끌어 온 에셋을 칸 어디에나 놓을 수 있다(33.13절 11 —
// UE SAssetDropTarget).
//
// 사용 예(값 칸 공장):
//   auto line = InspectorAssetLine::Make(allocator, menu, shaper, fontSize);
//   ... 값이 바뀔 때마다 line.Value()->Refresh() ...
//
// 수명: 셰이퍼·menu의 원본은 이 요소보다 오래 산다. UI 스레드 전용이다.
class InspectorAssetLine final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(InspectorAssetLine, ui::StackPanel)

public:
    // 켜짐은 Refresh 규칙으로 맞춰 둔다. 오류: menu 없음 InvalidArgument, 할당·콤보·단추 실패.
    static Result<SharedPtr<InspectorAssetLine>> Make(Allocator& allocator,
                                                      const SharedPtr<InspectorAssetMenu>& menu,
                                                      const SharedPtr<ui::TextShaper>& shaper,
                                                      float fontSize) noexcept;

    // Make가 쓴다.
    explicit InspectorAssetLine(Allocator& allocator) noexcept;
    ~InspectorAssetLine() noexcept override;

    // 지금 값으로 다시 맞춘다: 콤보 글·썸네일, 읽기 전용이면 콤보·Use Selected 끔(찾아가기는 둔다 —
    // UE와 같다), 찾아가기는 값이 있을 때만 켬. 오류: 짓지 않은 칸 NotReady, 글 셰이핑 오류.
    Result<void> Refresh() noexcept;

    // 썸네일이 있는 칸의 단추 아래에 content를 둔다(UE CustomContentSlot). 오류: 썸네일 없음
    // Unsupported, 할당 실패.
    Result<void> AddContent(const SharedPtr<ui::Element>& content, float gap) noexcept;

    // 칸의 부품이다(시험). 썸네일은 서비스가 없으면 null이다.
    InspectorAssetCombo* Combo() const noexcept {
        return combo_.Get();
    }

    InspectorAssetThumbnail* Thumbnail() const noexcept {
        return thumbnail_.Get();
    }

    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Result<void> Build(Allocator& allocator, const SharedPtr<InspectorAssetMenu>& menu,
                       const SharedPtr<ui::TextShaper>& shaper, float fontSize) noexcept;
    // 콤보와 단추를 한 줄에 둔다.
    Result<void> PlaceInOneLine() noexcept;
    // 썸네일 오른쪽에 콤보를, 그 아래에 단추를 둔다.
    Result<void> PlaceBesideThumbnail(Allocator& allocator) noexcept;
    void SyncEnabled() noexcept;

    SharedPtr<InspectorAssetMenu> menu_;
    SharedPtr<InspectorAssetThumbnail> thumbnail_;
    SharedPtr<InspectorAssetCombo> combo_;
    SharedPtr<ui::Button> use_;
    SharedPtr<ui::Button> browse_;
    // 썸네일 오른쪽의 세로 줄이다.
    SharedPtr<ui::StackPanel> side_;
    // 놓을 수 있는지를 칸에 겹쳐 보인다.
    EditorDropHint hint_;
};

} // namespace rocks::editor
