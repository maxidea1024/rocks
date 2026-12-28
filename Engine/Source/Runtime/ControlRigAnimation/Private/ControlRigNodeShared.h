#pragma once

#include "ControlRigNodeSettings.h"

#include <Base/Types.h>
#include <ControlRig/ControlRigBones.h>
#include <ControlRig/ControlRigData.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class AnimationBindContext;

// rig를 메시에 연결한 것이다. 같은 메시를 쓰는 캐릭터가 함께 쓴다.
class ControlRigNodeShared {
public:
    explicit ControlRigNodeShared(Allocator& allocator) noexcept
        : allocator_(allocator), variables_(allocator) {
    }

    // 읽지 못한 rig, 메시에 없는 본, 쓸 수 없는 변수의 핀은 경고로 남기고 연결을 이어 간다. 오류:
    // 다른 타입의 에셋 InvalidArgument, 할당 실패.
    Result<void> Bind(AnimationBindContext& context,
                      const ControlRigNodeSettings& settings) noexcept;

    // 실행할 수 없는 rig면 비어 있다.
    const SharedPtr<const ControlRigData>& Rig() const noexcept {
        return rig_;
    }

    const SharedPtr<const ControlRigBones>& Bones() const noexcept {
        return bones_;
    }

    // Settings::variables와 같은 차례의 변수 번호다. 쓸 수 없는 핀이면 RigProgram::NoIndex다.
    Span<const uint32> Variables() const noexcept {
        return variables_.View();
    }

private:
    Result<void> MakeBones(AnimationBindContext& context) noexcept;
    Result<void> WarnMissingBones(AnimationBindContext& context) const noexcept;
    Result<void> FindVariables(AnimationBindContext& context,
                               const ControlRigNodeSettings& settings) noexcept;

    Allocator& allocator_;
    SharedPtr<const ControlRigData> rig_;
    SharedPtr<const ControlRigBones> bones_;
    Array<uint32> variables_;
};

} // namespace rocks
