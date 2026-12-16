#pragma once

#include "InspectorTextMenu.h"

#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class Frame;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// Text 값 칸 뒤의 고급 메뉴 단추다(Docs/Design/Localization 6.4절 "LZ5c1 구현 규칙" — UE
// STextPropertyEditableTextBox의 SComboButton(화살표 없음, SimpleButton 모양)과 고급 메뉴).
// 아이콘은 모든 대상이 번역 대상이면 설정, 아니면 경고다(UE 1621–1636행 — 툴팁도 따라 바뀐다).
// 누르면 위에서부터 "Localize" 체크, Code Text 묶음(검색 콤보 — 코드 문구 등록부 사본의 키,
// Unlink), 읽기 전용 줄 (식별·원문·지금 언어 표시) 메뉴를 연다. 동작은 InspectorTextMenu가 한다.
//
// 사용 예(값 칸 공장):
//   auto options = SharedPtr<InspectorTextOptions>::TryMake(allocator, allocator, menu, shaper,
//                                                          platform, fontSize);
//   if (auto ready = options.Value()->Initialize(); !ready) { return ready; }
//
// 수명: 셰이퍼·menu의 원본은 단추보다 오래 산다. UI 스레드 전용이다.
class InspectorTextOptions final : public ui::MenuAnchor {
    ROCKS_UI_ELEMENT(InspectorTextOptions, ui::MenuAnchor)

public:
    InspectorTextOptions(Allocator& allocator, SharedPtr<InspectorTextMenu> menu,
                         SharedPtr<ui::TextShaper> shaper, ui::Platform platform,
                         float fontSize) noexcept;
    ~InspectorTextOptions() noexcept override;

    // 아이콘·모양·메뉴 함수를 둔다. 오류: 빈 menu·shaper InvalidArgument, 부품·Construct 오류.
    Result<void> Initialize() noexcept;
    // 아이콘·툴팁을 지금 상태로 맞춘다(값 칸 sync).
    Result<void> Refresh() noexcept;

    const SharedPtr<InspectorTextMenu>& Menu() const noexcept {
        return menu_;
    }

    // 메뉴를 만든다(MenuAnchor 메뉴 함수 — 시험이 열지 않고 부른다).
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;

private:
    Allocator& allocator_;
    SharedPtr<InspectorTextMenu> menu_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_{};
    float fontSize_ = 0;
    SharedPtr<ui::Frame> icon_;
    // 지금 아이콘이 경고인지다(같으면 brush·툴팁을 다시 두지 않는다).
    bool warning_ = false;
    bool iconSet_ = false;
};

} // namespace rocks::editor
