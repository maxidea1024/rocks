#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiFramework/Controls/CheckBox.h>

namespace rocks::editor {

struct InspectorRowUi;

inline ui::CheckState MeshCheckState(bool on) noexcept {
    return on ? ui::CheckState::Checked : ui::CheckState::Unchecked;
}

// 메시 Details 행의 글이 있는 체크다(글은 상자 오른쪽 — Docs/Design/MeshEditor 8.6절). subdued면
// 글이 흐리다. 글이 잘렸을 때만 툴팁이 전체를 보인다(호출자가 다른 툴팁을 달면 그것으로 바뀐다).
// 오류: 글 만들기·할당의 오류.
//
// 사용 예:
//   auto check = MakeMeshCheck(allocator, rowUi_, Text(CastShadowText), false, info.castShadow,
//                              Delegate<void(ui::CheckState)>::CreateLambda(...));
Result<SharedPtr<ui::CheckBox>> MakeMeshCheck(Allocator& allocator, const InspectorRowUi& ui,
                                              const Text& label, bool subdued, bool checked,
                                              Delegate<void(ui::CheckState)>&& onChanged) noexcept;

} // namespace rocks::editor
