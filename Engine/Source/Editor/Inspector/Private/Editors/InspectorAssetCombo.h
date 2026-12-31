#pragma once

#include "InspectorAssetMenu.h"

#include <UiFramework/Controls/ComboButton.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 에셋 칸의 메뉴 콤보다(Docs/Design/RocksStrata 33.13절 5 — UE SPropertyEditorAsset의
// SComboButton + SPropertyMenuAssetPicker). 글은 지금 에셋 이름이고(칸보다 길면 가운데를 줄인다),
// 누르면 Current Asset 묶음 (Edit·Copy·Paste·Clear)과 Browse 묶음(셸 에셋 선택기) 메뉴를 연다.
// 선택기에서 고르면 값을 쓰고 메뉴를 닫는다. 선택기를 만들 수 없으면 Browse 묶음이 비고 Warning 한
// 번이다.
//
// 사용 예(값 칸 공장):
//   auto combo = SharedPtr<InspectorAssetCombo>::TryMake(allocator, allocator, menu, shaper,
//                                                       fontSize);
//   if (auto ready = combo.Value()->Initialize(); !ready) { return ready; }
//
// 수명: 셰이퍼·menu의 원본은 콤보보다 오래 산다. UI 스레드 전용이다.
class InspectorAssetCombo final : public ui::ComboButton {
    ROCKS_UI_ELEMENT(InspectorAssetCombo, ui::ComboButton)

public:
    InspectorAssetCombo(Allocator& allocator, SharedPtr<InspectorAssetMenu> menu,
                        SharedPtr<ui::TextShaper> shaper, float fontSize) noexcept;
    ~InspectorAssetCombo() noexcept override;

    // 글 레이블과 메뉴 함수를 둔다. 오류: 레이블·Construct 오류.
    Result<void> Initialize() noexcept;
    // 글을 지금 값으로 다시 묶는다(값 칸 sync — 같은 글이면 셰이핑하지 않는다).
    Result<void> Refresh() noexcept;

    const SharedPtr<InspectorAssetMenu>& Menu() const noexcept {
        return menu_;
    }

private:
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;
    // 대신 쓰이는 에셋의 이름은 흐리게 보인다.
    void SyncColor() noexcept;

    Allocator& allocator_;
    SharedPtr<InspectorAssetMenu> menu_;
    SharedPtr<ui::TextShaper> shaper_;
    float fontSize_ = 0;
    SharedPtr<ui::TextLabel> label_;
    // Browse 묶음을 만들지 못한 Warning을 한 번만 남겼는지다.
    bool browseWarned_ = false;
};

} // namespace rocks::editor
