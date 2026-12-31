#pragma once

#include <Core/Text/StringView.h>
#include <Object/TypeLease.h>

namespace rocks::editor {

// 작은 struct(벡터, 색, 회전)의 멤버 이름을 선언 순서로 담는다. `[x,y,z]`처럼 이름 없이 주고받는
// 배열의 순서다. 필드 테이블(TypeSchema::fields)은 안정 ID 순이라 그대로 쓰면 축이 뒤섞인다. 선언
// 순서는 편집 블록(TypeEditorMeta::fieldOrder)에 있다.
//
// 사용 예:
//   const AgentStructMembers members(slot.structView);
//   for (usize index = 0; index < members.Count(); ++index) { Use(members.Name(index)); }
//
// 이름은 스키마의 글을 빌린다. view를 준 TypeLease보다 오래 쓰지 않는다.
class AgentStructMembers final {
public:
    // 배열로 줄여 쓰는 멤버 수의 상한이다.
    static constexpr usize MaxMembers = 4;

    // view가 비었거나, 멤버가 상한보다 많거나, 선언 순서를 모르면 비어 있다.
    explicit AgentStructMembers(StructView view) noexcept;

    usize Count() const noexcept {
        return count_;
    }

    StringView Name(usize index) const noexcept {
        return names_[index];
    }

private:
    StringView names_[MaxMembers];
    usize count_ = 0;
};

} // namespace rocks::editor
