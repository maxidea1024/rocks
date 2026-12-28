#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <IkRig/IkRigTemplate.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <PoseRetarget/RetargetPose.h>

namespace rocks {

class ObjectRegistry;
class RetargetProfileSet;

// 에셋의 step 정의가 실행용 step을 만들 때 보는 것이다(Docs/Design/PoseRetarget 5.1절). 만드는
// 동안만 있다.
class ROCKS_POSERETARGET_API RetargetStepCreateContext {
public:
    virtual ~RetargetStepCreateContext() noexcept = default;

    // rig의 실행 사본이다. 같은 rig는 한 번만 만든다. 비운 handle은 대상 rig다. 오류: rig를 읽지
    // 못함, OutOfMemory.
    virtual Result<SharedPtr<const IkRigTemplate>> Rig(ObjectHandle rig) noexcept = 0;

    // 대상의 리타깃 pose다. 없으면 nullptr이다.
    virtual const RetargetPose* FindTargetPose(Name name) const noexcept = 0;

    ObjectRegistry& Assets() const noexcept {
        return assets_;
    }

    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    // 만든 step이 쓸 메모리다.
    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    // 로그에 적을 에셋의 이름과 step의 번호다.
    StringView AssetName() const noexcept {
        return assetName_;
    }

    uint32 StepIndex() const noexcept {
        return step_;
    }

    // 켠 프로필이다. 엔진 안에서 목표 step의 값을 덮을 때 쓴다. 없으면 nullptr이다.
    const RetargetProfileSet* Profiles() const noexcept {
        return profiles_;
    }

protected:
    RetargetStepCreateContext(ObjectRegistry& assets, const ObjectAccessContext& access,
                              Allocator& allocator) noexcept
        : assets_(assets), access_(access), allocator_(allocator) {
    }

    RetargetStepCreateContext(const RetargetStepCreateContext&) = delete;
    RetargetStepCreateContext& operator=(const RetargetStepCreateContext&) = delete;

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Allocator& allocator_;
    StringView assetName_;
    uint32 step_ = 0;
    const RetargetProfileSet* profiles_ = nullptr;
};

} // namespace rocks
