#pragma once

#include "../SkeletonAssetCreate.h"

namespace rocks::editor {

class AnimationGraphEditorNodes;

// 새 그래프의 이름을 지을 때 처음 보이는 이름이다.
inline constexpr StringView NewAnimationGraphName = "NewAnimationGraph";

// 새 AnimationGraph의 만들기다(Docs/Design/AnimationGraph 24.3절): 결과 노드 하나와 고른
// 스켈레톤을 적는다. 컴파일하지 않는다. nodes는 만들기가 끝날 때까지 산다.
//
// 사용 예:
//   BeginSkeletonAssetCreate(services, start, AnimationGraphAssetKind(services.extensions, nodes));
SkeletonAssetKind AnimationGraphAssetKind(const ShellExtensions& extensions,
                                          AnimationGraphEditorNodes& nodes) noexcept;

} // namespace rocks::editor
