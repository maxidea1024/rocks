#pragma once

#include <Core/Text/StringView.h>
#include <IkRig/IkSolverLinkKind.h>

namespace rocks {

// 솔버 정의에서 본이나 목표를 적는 칸 하나다(Docs/Design/IkRig 6.2절). 경로는 정의 객체에서 잰 속성
// 경로이고 정적 문자열이어야 한다. 칸의 타입은 Name, Goals와 Bones는 struct 배열이다.
//
//   static constexpr IkSolverLink fields[] = {
//       IkSolverLink::StartBone("settings.startBone"),
//       IkSolverLink::Goal("settings.goal", "settings.endBone"),
//   };
struct IkSolverLink {
    static constexpr IkSolverLink StartBone(StringView path) noexcept {
        return {IkSolverLinkKind::StartBone, path};
    }

    static constexpr IkSolverLink EndBone(StringView path) noexcept {
        return {IkSolverLinkKind::EndBone, path};
    }

    // followingBonePath는 목표의 본을 함께 적는 칸이다. 없으면 비워 둔다.
    static constexpr IkSolverLink Goal(StringView path,
                                       StringView followingBonePath = {}) noexcept {
        return {IkSolverLinkKind::Goal, path, followingBonePath};
    }

    static constexpr IkSolverLink Goals(StringView path) noexcept {
        return {IkSolverLinkKind::Goals, path};
    }

    static constexpr IkSolverLink Bones(StringView path) noexcept {
        return {IkSolverLinkKind::Bones, path};
    }

    IkSolverLinkKind kind = IkSolverLinkKind::StartBone;
    StringView path{};
    StringView followingBonePath{};
};

} // namespace rocks
