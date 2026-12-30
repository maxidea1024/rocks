#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class ControlRigBones;
class PoseSkeleton;

namespace detail {

// 메시의 본과 소켓으로 rig가 읽을 뼈대를 만든다(Docs/Design/ControlRig 11.2절). 오류:
// ControlRigBones::Create와 같다.
Result<SharedPtr<const ControlRigBones>>
MakeMeshRigBones(const PoseSkeleton& bones, Span<const Name> curves, Allocator& allocator) noexcept;

} // namespace detail
} // namespace rocks
