#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <UiFramework/Numeric/NumericKind.h>

namespace rocks {

struct EditNumber;
struct FieldSchema;

} // namespace rocks

namespace rocks::ui {

class NumericEntryBox;

} // namespace rocks::ui

namespace rocks::editor {

// 메시 Details의 숫자 칸 도우미다(Docs/Design/MeshEditor 9.5절 3).

// 메타 수의 값이다(없으면 빈 값).
Optional<double> FieldLimit(const EditNumber& number) noexcept;

// 칸이 보이는 수다: 저장된 값이 필드 범위 밖이면 칸은 잘라 보이고, 초점을 잃을 때 자른 값을
// 확정한다. field가 null이면 그대로다. scale은 칸의 수 ÷ 저장 값이고, value는 칸의 수다.
double ClampToField(const FieldSchema* field, double value, double scale = 1.0) noexcept;

// 두 수가 칸에 같은 글로 보이는지다(고치지 않고 초점을 잃으면 반올림된 글이 확정된다 — 그것은
// 편집이 아니다).
bool ShowsSameNumber(double left, double right, ui::NumericKind kind,
                     Allocator& allocator) noexcept;

// 칸을 value로 맞춘다. 치는 중인 칸은 글자를 두지만, 그 글이 앞서 맞춘 값 shown 그대로면(아직
// 고치지 않았으면) 새 값의 글로 바꾼다 — 초점을 잃을 때 옛 값을 확정하지 않게 한다.
Result<void> ShowNumber(ui::NumericEntryBox& box, ui::NumericKind kind, double shown, double value,
                        Allocator& allocator) noexcept;

} // namespace rocks::editor
