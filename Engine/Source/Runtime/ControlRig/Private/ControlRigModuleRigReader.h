#pragma once

#include <ControlRig/ControlRigModuleRig.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>

namespace rocks {

class ControlRig;
class RigNodeRegistry;

// 모듈 rig에서 조립 rig가 쓸 자료를 만든다. 요소와 커넥터를 먼저 검사한다. nodes가 없으면
// 프로그램을 연결하지 않고 편집기의 변수 목록을 읽는다. 오류: 모듈 rig에 잘못이 있거나 컴파일하지
// 않았으면 InvalidArgument, OutOfMemory.
Result<SharedPtr<const ControlRigModuleRig>> ReadControlRigModuleRig(const ControlRig& rig,
                                                                     const RigNodeRegistry* nodes,
                                                                     NamePool& names,
                                                                     Allocator& allocator) noexcept;

} // namespace rocks
