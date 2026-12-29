#pragma once

#include <Base/Types.h>
#include <IkRig/IkRigIssue.h>

namespace rocks {

// 솔버 객체에서 칸 하나까지의 이름이다. 이름은 모두 정적 문자열이어야 한다.
//
//   context.NeedBone("settings.startBone", settings.startBone);
//   context.NeedGoal({"settings.goals", index, "goal"}, settings.goals[index].goal);
struct IkRigFieldPath {
    constexpr IkRigFieldPath(const char* name) noexcept : field(name) {
    }

    // 목록 list의 index번째 항목에 있는 칸이다.
    constexpr IkRigFieldPath(const char* list, usize index, const char* name) noexcept
        : field(list), item(static_cast<uint32>(index)), itemField(name) {
    }

    const char* field;
    uint32 item = IkRigIssue::None;
    const char* itemField = "";
};

} // namespace rocks
