#pragma once

#include <Animation/Skeleton.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 열린 스켈레톤의 슬롯을 고르는 목록으로 읽는다. 적혀 있는 순서이고, 어디에도 적혀 있지 않은
// DefaultSlot은 DefaultGroup의 맨 앞에 더한다(FindAnimationSlotGroup과 같은 규칙이다). 그 그룹도
// 없으면 맨 앞에 만든다. 오류: 풀리지 않는 스켈레톤, 할당 실패. 실패하면 out은 비어 있다.
//
// 사용 예(그룹마다 묶은 메뉴):
//   Array<AnimationSlotGroup> groups(allocator);
//   if (auto read = ReadSkeletonSlots(packages, edits.Skeleton(), groups); !read) { ... }
Result<void> ReadSkeletonSlots(EditorPackageSet& packages, ObjectHandle skeleton,
                               Array<AnimationSlotGroup>& out) noexcept;

} // namespace rocks::editor
