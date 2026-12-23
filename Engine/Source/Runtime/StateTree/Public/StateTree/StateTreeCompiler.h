#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <StateTree/StateTreeTemplate.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// StateTree 에셋 tree를 실행 사본으로 컴파일한다(UE FStateTreeCompiler — Docs/Design/StateTree
// 3.7절, SRD2). 에셋 Registry 소유 스레드에서 부른다. 순서는 UE CompileInternalImpl 그대로다:
// 상태(전위 번호) → evaluator → 전역 task → 상태 task와 매개변수 자리 → 상태마다 enter condition과
// 전환 → 상태마다 consideration → id 표. 진단은 LogStateTree Error·Warning이고 모두 `State Tree
// ({Asset})`로 시작한다. 한 단계 안의 Error는 모두 알리고 그 단계 끝에서 실패한다(반환 오류는 첫
// Error의 것). 실패하면 만든 실행 노드·기본값을 모두 소멸한다.
//
// 오류: 빈 tree handle·StateTree 아님은 InvalidArgument(빌리기 오류는 그 오류), 구조 오류
// InvalidArgument(뿌리 없음·두 번 나온 상태·노드·전환, 빈 condition·consideration, id 빈 값·중복,
// 풀 수 없는 전환 대상, Copy·Multiply 편집 값, 잘못된 weight), 상한 CapacityExceeded(상태
// 0xFFFC·깊이 8·task 32·완료 bit 32·노드 수), 아직 받지 않는 값 Unsupported(3.5절), 노드 만들기
// 오류, 할당 실패.
//
// 사용 예:
//   auto built = BuildStateTreeTemplate(assets, assets.OwnerAccess(), tree, allocator);
//   if (!built) { return Result<void>::Failure(built.Error()); }
ROCKS_STATETREE_API Result<SharedPtr<const StateTreeTemplate>>
BuildStateTreeTemplate(ObjectRegistry& assets, const ObjectAccessContext& access, ObjectHandle tree,
                       Allocator& allocator) noexcept;

} // namespace rocks
