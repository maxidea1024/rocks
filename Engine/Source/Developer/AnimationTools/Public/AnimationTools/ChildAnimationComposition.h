#pragma once

#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

// 파생 컴포지션(UE Child Montage)을 부모와 합친다(Docs/Design/AnimationComposition 14장). 자식은
// 부모와의 연결과 바꿀 클립만 저장하고 나머지 필드는 비어 있다. 컴포지션의 내용을 읽는 도구는
// 필드를 바로 읽지 않고 ReadMergedAnimationComposition을 쓴다.
//
// 스레드: 모두 에셋 객체 Registry의 소유 스레드 전용이다.
namespace rocks {

class ObjectRegistry;

// 부모가 있는 컴포지션인지다. 부모를 쓸 수 있는지는 보지 않는다. 편집기 데이터가 없는 빌드에서는
// 늘 거짓이다.
ROCKS_ANIMATIONTOOLS_API bool
IsChildAnimationComposition(const AnimationComposition& composition) noexcept;

// child의 부모와 바꿀 클립을 합친 내용을 target에 쓴다. target은 비어 있는 다른 컴포지션이거나
// child 자신이다. parent, substitutions, skeleton, previewMesh는 쓰지 않는다. 바뀐 클립의
// 세그먼트는 타임라인 길이를 지키게 환산하므로 섹션과 이벤트의 시간은 부모와 같다.
//
// 사용 예(부모에서 떼기 — 실행 취소 기록 안에서):
//   auto merged = MergeChildAnimationComposition(registry, access, child, child, issues);
//   if (merged) { ... parent를 null로, substitutions를 비운다 ... }
//
// issues에는 합치면서 찾은 문제를 더한다: 부모를 쓸 수 없으면 Parent 하나(함수도 실패한다), 쓸 수
// 없는 바꾸기는 Substitution(그 클립은 바꾸지 않고 합친다 — 함수는 성공한다). 합친 내용의 규칙은
// 보지 않는다(ValidateAnimationComposition).
// 오류: 부모가 없거나 쓸 수 없으면 InvalidArgument나 부모를 푸는 오류, 참조 쓰기와 할당의 오류.
// 부모를 쓸 수 없으면 target은 그대로다. 그 밖의 실패에서는 일부만 쓰였을 수 있다.
ROCKS_ANIMATIONTOOLS_API Result<void>
MergeChildAnimationComposition(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle child, ObjectHandle target,
                               Array<AnimationCompositionDiagnostic>& issues) noexcept;

// composition에서 MergeChildAnimationComposition이 쓰는 필드를 모두 새 객체의 값으로 되돌린다.
// 자신에게 합친 자식을 원래대로 만들 때 쓴다(쿠킹). 할당하지 않는다.
// 오류: composition을 푸는 오류, 참조 쓰기의 오류.
ROCKS_ANIMATIONTOOLS_API Result<void>
ClearMergedAnimationComposition(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle composition) noexcept;

using AnimationCompositionReader = Delegate<Result<void>(const AnimationComposition&)>;

// composition을 재생할 때의 내용으로 read를 한 번 부른다. 독립 컴포지션은 그대로 주고, 자식은
// 부모와 합친 임시 객체를 준다. 임시 객체의 skeleton은 자식의 것이고 parent는 비어 있다. 받은
// 참조는 read 안에서만 쓴다.
//
// 사용 예:
//   auto done = ReadMergedAnimationComposition(
//       registry, access, attack,
//       AnimationCompositionReader::CreateLambda(
//           [&](const AnimationComposition& merged) noexcept { return ReadSlots(merged); }));
//
// issues가 있으면 합치면서 찾은 문제를 더한다. 오류: composition을 푸는 오류,
// MergeChildAnimationComposition의 오류(이때 read를 부르지 않는다), read의 오류.
ROCKS_ANIMATIONTOOLS_API Result<void>
ReadMergedAnimationComposition(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle composition, const AnimationCompositionReader& read,
                               Array<AnimationCompositionDiagnostic>* issues = nullptr) noexcept;

} // namespace rocks
