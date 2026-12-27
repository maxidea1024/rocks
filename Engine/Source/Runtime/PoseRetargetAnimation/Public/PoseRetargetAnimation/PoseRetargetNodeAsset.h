#pragma once

#include <AnimationGraph/AnimationNodeAsset.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <PoseRetarget/RetargetGameValueKind.h>
#include <PoseRetarget/RetargetTemplate.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 그래프 자료가 갖는 PoseRetarget 에셋의 실행 사본이다(Docs/Design/AnimationGraph 22.1절).
class PoseRetargetNodeAsset final : public AnimationNodeAssetOf<PoseRetargetNodeAsset> {
public:
    // 에셋이 받는 게임 값이다. 노드가 자기 핀과 맞춰 본다.
    struct GameValue {
        Name name;
        RetargetGameValueKind kind = RetargetGameValueKind::Number;
    };

    // source는 사본을 만든 에셋 객체다. retarget은 비어 있지 않아야 한다.
    PoseRetargetNodeAsset(ObjectHandle source, SharedPtr<const RetargetTemplate> retarget,
                          Array<GameValue> gameValues) noexcept
        : source_(source), retarget_(Move(retarget)), gameValues_(Move(gameValues)) {
    }

    // 같은 에셋의 사본인지 비교하는 데만 쓴다. 에셋은 이미 내려갔을 수 있다.
    ObjectHandle Source() const noexcept {
        return source_;
    }

    const SharedPtr<const RetargetTemplate>& Retarget() const noexcept {
        return retarget_;
    }

    Span<const GameValue> GameValues() const noexcept {
        return gameValues_.View();
    }

private:
    ObjectHandle source_;
    SharedPtr<const RetargetTemplate> retarget_;
    Array<GameValue> gameValues_;
};

// PoseRetarget 에셋에서 실행 사본을 만든다(AnimationReadNodeAssetFn). isActiveByDefault인 프로필을
// 켠다. 오류는 BuildRetargetTemplate과 같다.
ROCKS_POSERETARGETANIMATION_API Result<SharedPtr<const AnimationNodeAsset>>
ReadPoseRetargetNodeAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle asset, Allocator& allocator) noexcept;

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PoseRetargetNodeAsset, ROCKS_POSERETARGETANIMATION_API)
