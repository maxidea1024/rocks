#pragma once

#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class Allocator;
struct ObjectAccessContext;
class ObjectRegistry;
} // namespace rocks

namespace rocks::editor {

// 참조를 담은 칸의 도구 경로(`slots[2].defaultBus`)를 디테일 패널과 같은 표시 이름으로
// 바꾼다(`Slots[2].Default Bus`). 배열 순번과 map의 키는 그대로다. 객체가 사라졌거나 경로를 풀 수
// 없으면 location을 그대로 보인다. 빈 location이면 빈 글이다.
//
// allocator는 부르는 동안만 쓴다.
//
// 사용 예:
//   row.shownLocation = ReferenceLocationText(allocator, registry, access, reference.object,
//                                             reference.location.View());
Text ReferenceLocationText(Allocator& allocator, ObjectRegistry& registry,
                           const ObjectAccessContext& access, ObjectHandle object,
                           StringView location) noexcept;

} // namespace rocks::editor
