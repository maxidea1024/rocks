#pragma once

#include <Animation/AnimationDiagnostic.h>
#include <AnimationRuntime/SharedAnimationClip.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectRegistry.h>

// 에셋의 클립 목록에서 공용 클립을 읽는다. 컴포지션(Docs/Design/AnimationComposition 4.5절)과
// 애니메이션 블렌드(Docs/Design/AnimationBlend 3.3절)가 함께 쓴다.
namespace rocks::shared_animation_clip_detail {

// handle이 가리키는 T를 빌려 fn(값)을 부른다.
template <class T, class Fn>
Result<void> WithObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle handle, Fn&& fn) noexcept {
    auto borrowed = registry.Resolve<T>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    return fn(static_cast<const T&>(*value.Value()));
}

// 클립 하나를 읽지 못한 까닭이다.
struct ClipReadFailure {
    // issue가 None이면 클립의 규칙이 아니라 할당이나 참조의 오류다.
    ClipDiagnostic clip;
    // 클립 목록의 번호다. 기준 클립이면 그것을 쓰는 가산 클립의 번호다.
    uint32 index = 0;
};

// handles의 클립을 순서대로 읽어 clips에 붙이고, 목록에 없는 가산 기준 클립을 그 뒤에 붙인다.
// 실패하면 failure를 채운다.
//
// 계약: clips는 비어 있다. 실패하면 clips의 내용은 정하지 않는다.
Result<void> ReadSharedAnimationClips(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      const Skeleton& skeleton, Span<const ObjectHandle> handles,
                                      Array<SharedAnimationClip>& clips,
                                      ClipReadFailure& failure) noexcept;

} // namespace rocks::shared_animation_clip_detail
