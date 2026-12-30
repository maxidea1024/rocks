#pragma once

#include <Localization/Loc.h>

namespace rocks::editor {

// 스켈레톤 보기 옵션의 글 가운데 두 곳에서 쓰는 것이다(UE AnimViewportShowCommands.cpp).
inline constexpr TextLiteral MultiColorBonesText =
    Loc("SkeletalMeshEditor.Commands.MultiColorBones", "Multi-Color Bones");
inline constexpr TextLiteral MultiColorBonesToolTip = Loc(
    "SkeletalMeshEditor.Commands.MultiColorBonesToolTip", "Display skeleton with multiple colors");

} // namespace rocks::editor
