#pragma once

#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>

namespace rocks::ui {

// outer 아래 비어 있는 자식 이름을 out에 쓴다(53.5.1절 1항 — 확장 객체와 CreateInstance 소스).
// base가 비어 있으면 base, 아니면 base_2, base_3, … 의 처음 빈 이름이다(옛 객체가 GC 전이라 이름을
// 아직 쥐고 있어도 겹치지 않는다). 오류: 빈 base InvalidArgument, 후보를 다 써도 없으면
// CapacityExceeded, 조회·붙이기 오류는 그대로다.
Result<void> FindFreeChildName(ObjectRegistry& objects, ObjectHandle outer, StringView base,
                               StringBuilderBase& out) noexcept;

} // namespace rocks::ui
