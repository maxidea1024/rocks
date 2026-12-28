#pragma once

#include <AnimationGraph/AnimationNodeAsset.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <IkRig/IkRigTemplate.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 그래프 자료가 갖는 IkRig 에셋의 실행 사본이다(Docs/Design/AnimationGraph 22.1절).
class IkRigNodeAsset final : public AnimationNodeAssetOf<IkRigNodeAsset> {
public:
    // rig는 비어 있지 않아야 한다.
    explicit IkRigNodeAsset(SharedPtr<const IkRigTemplate> rig) noexcept : rig_(Move(rig)) {
    }

    const SharedPtr<const IkRigTemplate>& Rig() const noexcept {
        return rig_;
    }

private:
    SharedPtr<const IkRigTemplate> rig_;
};

// IkRig 에셋에서 실행 사본을 만든다(AnimationReadNodeAssetFn). 오류는 BuildIkRigTemplate과 같다.
ROCKS_IKRIGANIMATION_API Result<SharedPtr<const AnimationNodeAsset>>
ReadIkRigNodeAsset(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle asset,
                   Allocator& allocator) noexcept;

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::IkRigNodeAsset, ROCKS_IKRIGANIMATION_API)
