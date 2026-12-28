#pragma once

#include <ControlRig/ControlRigData.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// asset을 실행할 자료로 바꾼다. 게임 스레드에서 부른다. 오류: 레지스트리에 이름 pool이 없으면
// NotReady, 에셋을 열 수 없는 오류, ReadControlRigData의 오류.
Result<SharedPtr<const ControlRigData>> LoadControlRigData(ObjectRegistry& registry,
                                                           const ObjectAccessContext& access,
                                                           ObjectHandle asset,
                                                           Allocator& allocator) noexcept;

} // namespace rocks
