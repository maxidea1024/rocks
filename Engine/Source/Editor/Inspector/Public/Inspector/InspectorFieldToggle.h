#pragma once

#include <Core/Delegate.h>
#include <Localization/Text.h>
#include <UiFramework/Controls/CheckState.h>

namespace rocks::editor {

// 배치가 필드 행 이름 앞에 두는 체크 상자다(Docs/Design/RocksStrata 29장 ST6d14 — UE
// FLandscapeProxyUIDetails의 덮어쓰기 상자). 상자가 행을 여닫고, 여닫는 뜻과 쓰기는 배치 주인이
// 정한다. InspectorLayoutBuilder::SetFieldToggle에 넘긴다.
//
// state(필수)는 Inspector가 값을 다시 읽을 때마다 묻는다. Unchecked면 행과 자식 행이 꺼지고
// 쓰기도 거절한다.
// Indeterminate는 대상마다 다르다는 뜻이고 행은 켜진 모양이다. 여기서 객체를 고치거나 보기를 다시
// 짓지 않는다.
// change(필수)는 사용자가 누를 때 켤지를 받는다(섞임에서 누르면 켜기다). 쓰기와 Transaction은
// 배치 주인의 몫이고, 끝나면 Inspector가 값을 다시 읽는다.
// reset(선택)이 있으면 되돌리기 화살표가 Unchecked가 아닐 때 보이고 누르면 이것을 부른다. 비면
// 필드의 보통 되돌리기다.
// toolTip(선택)은 체크 상자의 툴팁이다.
//
// delegate는 보기가 놓이거나 다시 지어질 때까지 불릴 수 있다. 잡은 상태의 수명은 배치 주인의
// 몫이다. UI 스레드 전용이다.
//
// 사용 예:
//   InspectorFieldToggle toggle;
//   toggle.state = Delegate<ui::CheckState()>::CreateLambda([view]() noexcept {
//       return view->IsOverridden() ? ui::CheckState::Checked : ui::CheckState::Unchecked;
//   });
//   toggle.change = Delegate<void(bool)>::CreateLambda(
//       [view](bool enabled) noexcept { view->SetOverridden(enabled); });
//   if (auto set = layout.SetFieldToggle("castShadow", Move(toggle)); !set) { return set; }
struct InspectorFieldToggle {
    Delegate<ui::CheckState()> state{};
    Delegate<void(bool)> change{};
    Delegate<void()> reset{};
    Text toolTip{};
};

} // namespace rocks::editor
