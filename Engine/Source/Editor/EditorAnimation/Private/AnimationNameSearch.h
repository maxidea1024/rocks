#pragma once

#include <AnimationTools/AnimationNameEditing.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class NamePool;

} // namespace rocks

namespace rocks::editor {

// 이름을 고르는 목록에 넣을 이름을 모은다(Docs/Design/AnimationComposition 13.16.7절). UI 스레드
// 전용이다.

// names의 글을 out 끝에 더한다. None은 뺀다. 오류: 모르는 이름, 할당 실패.
Result<void> AddAnimationNames(NamePool& pool, Span<const Name> names, Array<String>& out) noexcept;

// 스켈레톤이 skeleton인 모든 클립과 컴포지션이 쓰는 kind의 이름을 out에 더한다. 닫힌 에셋은 열지
// 않고 색인의 태그를 읽고, 열린 에셋은 저장하지 않은 값을 읽는다. 그런 다음 out 전체를 이름의
// 순서로 놓고 대소문자만 다른 것은 하나만 남긴다. skeleton이 null이면 더하는 것이 없다. 읽지 못한
// 열린 에셋은 Warning을 남기고 건너뛴다. 오류: 할당 실패.
//
// 사용 예:
//   Array<String> names(allocator);
//   auto done = AddAnimationNames(pool, own, names);
//   done = done ? CollectAnimationNames(packages, skeleton, AnimationNameKind::Notify, names)
//               : Move(done);
Result<void> CollectAnimationNames(EditorPackageSet& packages, ObjectHandle skeleton,
                                   AnimationNameKind kind, Array<String>& out) noexcept;

} // namespace rocks::editor
