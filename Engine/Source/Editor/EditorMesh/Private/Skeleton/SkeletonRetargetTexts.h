#pragma once

#include <Animation/Skeleton.h>
#include <Core/Result.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>

// Skeleton 트리의 translation retargeting 방식의 글이다(Docs/Design/MeshEditor 17.9절 MX9e2 — UE
// SkeletonTreeBoneItem.cpp·SSkeletonTree.cpp).
namespace rocks::editor {

// 방식의 이름이다("Animation Scaled"). 오류: EnumeratorDisplayName의 오류.
Result<Text> RetargetModeName(BoneTranslationRetarget mode) noexcept;

// 메뉴 항목의 도움말이다.
TextLiteral RetargetModeToolTip(BoneTranslationRetarget mode) noexcept;

// 고른 본과 모든 자손을 바꾸는 문맥 메뉴 항목의 글이다.
TextLiteral RecursiveRetargetText(BoneTranslationRetarget mode) noexcept;

} // namespace rocks::editor
