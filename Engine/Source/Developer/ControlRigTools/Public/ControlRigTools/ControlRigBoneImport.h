#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>

namespace rocks {

class ControlRig;
class Skeleton;

#if ROCKS_WITH_EDITOR_DATA

// 스켈레톤의 본을 rig로 가져온다(Docs/Design/ControlRig 8.9절, UE URigHierarchyController::
// ImportBones). 가상 본도 가져온다. 다시 부르면 스켈레톤에 맞춘다.
//
// - 가져온 본은 목록의 앞에 스켈레톤의 차례로 온다. 가상 본은 그 뒤다. 나머지는 하던 차례다.
// - 이름이 같은 본이 이미 있으면 부모와 변환만 바꾼다. 태그와 메타데이터는 남는다. rig가 더한
//   본이었으면 그대로 rig의 본이라, 스켈레톤에서 없어져도 남는다.
// - 전에 가져온 본이 스켈레톤에 없으면 뺀다. 그 본을 따르던 요소는 위의 남은 요소를 제자리에서
//   따른다.
//
// 사용 예:
//   if (auto imported = ImportRigBones(skeleton, names, rig); !imported) { ... }
//
// 인자: names는 skeleton과 rig의 Name을 발급한 pool이다.
// 오류: 잘못된 스켈레톤(ValidateSkeleton의 오류), 부모를 바꿔야 하는데 rig의 계층이 잘못됨
// InvalidArgument, 요소가 RigHierarchy::MaxElements를 넘음 CapacityExceeded, 할당 실패. 실패하면
// rig는 그대로다. 스레드: rig와 skeleton의 소유 스레드.
ROCKS_CONTROLRIGTOOLS_API Result<void> ImportRigBones(const Skeleton& skeleton, NamePool& names,
                                                      ControlRig& rig) noexcept;

// 스켈레톤의 커브 가운데 rig에 없는 것을 커브 요소로 더한다(UE ImportCurves). 있는 커브는 두고,
// 스켈레톤에서 없어진 커브도 빼지 않는다. 오류: 요소가 너무 많음 CapacityExceeded, 할당 실패.
// 실패하면 rig는 그대로다.
ROCKS_CONTROLRIGTOOLS_API Result<void> ImportRigCurves(const Skeleton& skeleton,
                                                       ControlRig& rig) noexcept;

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
