#pragma once

#include <Core/TypeKey.h>

namespace rocks {

// 다른 모듈의 노드가 쓰는 에셋의 실행 자료다(Docs/Design/AnimationGraph 22.1절). 에셋 객체를 쥐지
// 않고, 만든 뒤 바꾸지 않는다. 같은 그래프를 쓰는 캐릭터가 여러 스레드에서 함께 읽는다.
//
// 바로 상속하지 않고 AnimationNodeAssetOf를 쓴다.
class AnimationNodeAsset {
public:
    AnimationNodeAsset(const AnimationNodeAsset&) = delete;
    AnimationNodeAsset& operator=(const AnimationNodeAsset&) = delete;
    virtual ~AnimationNodeAsset() noexcept = default;

    // T로 만든 것이면 그것이고, 아니면 nullptr이다.
    template <class T>
    const T* As() const noexcept {
        return key_ == TypeKeyOf<T>() ? static_cast<const T*>(this) : nullptr;
    }

private:
    template <class T>
    friend class AnimationNodeAssetOf;

    explicit AnimationNodeAsset(const void* key) noexcept : key_(key) {
    }

    const void* key_;
};

// T의 바탕이다. T의 헤더에 ROCKS_DECLARE_NATIVE_TYPE_KEY를, cpp에 DEFINE을 둔다. 없으면
// Modular에서 만든 모듈과 읽는 모듈의 키가 다르다.
//
//   class IkRigNodeAsset final : public AnimationNodeAssetOf<IkRigNodeAsset> {
//   public:
//       explicit IkRigNodeAsset(SharedPtr<const IkRigTemplate> rig) noexcept : rig(Move(rig)) {}
//       const SharedPtr<const IkRigTemplate> rig;
//   };
template <class T>
class AnimationNodeAssetOf : public AnimationNodeAsset {
protected:
    AnimationNodeAssetOf() noexcept : AnimationNodeAsset(TypeKeyOf<T>()) {
    }
};

} // namespace rocks
