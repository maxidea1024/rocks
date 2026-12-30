#pragma once

#include <ControlRig/ControlRigProblem.h>
#include <ControlRig/RigHierarchy.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

class ControlRig;

// 에셋에 적은 요소로 계층을 만든다(Docs/Design/ControlRig 8.2절). out의 앞 내용은 지운다. 요소의
// 번호는 rig.elements의 번호와 같다.
//
// 모듈 rig면 혼자 돌릴 때의 계층이다(18.4절). 커넥터인 부모는 그 previewTargets의 첫 요소이고, 그런
// 요소가 없으면 따르지 않는다. 커넥터의 잘못도 함께 본다. 조립 rig면 모듈의 요소는 들지 않는다.
//
// 사용 예:
//   RigHierarchy hierarchy(allocator);
//   Array<ControlRigProblem> problems(allocator);
//   if (auto built = BuildRigHierarchy(rig, hierarchy, &problems); !built) {
//       for (const ControlRigProblem& problem : problems) { ShowProblem(problem); }
//   }
//
// 오류: 잘못이 하나라도 있으면 InvalidArgument이고 problems를 주면 모두 담는다(앞 내용은 지운다),
// 요소가 RigHierarchy::MaxElements보다 많으면 CapacityExceeded, 할당 실패. 실패하면 out은 비어
// 있다. 스레드: rig의 소유 스레드.
ROCKS_CONTROLRIG_API Result<void>
BuildRigHierarchy(const ControlRig& rig, RigHierarchy& out,
                  Array<ControlRigProblem>* problems = nullptr) noexcept;

} // namespace rocks
