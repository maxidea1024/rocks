#pragma once

#include <AnimationGraph/AnimationNodeAsset.h>
#include <ControlRig/ControlRigData.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 그래프 자료가 갖는 ControlRig 에셋의 실행 사본이다(Docs/Design/AnimationGraph 22.1절).
class ControlRigNodeAsset final : public AnimationNodeAssetOf<ControlRigNodeAsset> {
public:
    // rig가 비어 있으면 실행할 수 없는 에셋이다. 노드는 입력을 그대로 낸다.
    explicit ControlRigNodeAsset(SharedPtr<const ControlRigData> rig) noexcept : rig_(Move(rig)) {
    }

    const SharedPtr<const ControlRigData>& Rig() const noexcept {
        return rig_;
    }

private:
    SharedPtr<const ControlRigData> rig_;
};

// ControlRig 에셋에서 실행 사본을 만든다(AnimationReadNodeAssetFn). 컴파일하지 않았거나 읽지
// 못하는 rig는 빈 사본으로 성공한다. rig 하나가 틀렸다고 캐릭터의 애니메이션이 모두 멈추지 않는다.
// 까닭은 로그에 나온다. 오류: 에셋이 없거나 다른 타입, 할당 실패.
ROCKS_CONTROLRIGANIMATION_API Result<SharedPtr<const AnimationNodeAsset>>
ReadControlRigNodeAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle asset, Allocator& allocator) noexcept;

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ControlRigNodeAsset, ROCKS_CONTROLRIGANIMATION_API)
