#pragma once

#include <Animation/Composition/AnimationCompositionSlotTrack.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <AnimationRuntime/Composition/AnimationCompositionClip.h>
#include <AnimationRuntime/Composition/AnimationCompositionTrack.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectRegistry.h>

// 에셋에서 재생 자료를 읽는 데 함께 쓰는 조각이다(Docs/Design/AnimationComposition 4.5, 6.10절).
namespace rocks::animation_composition_detail {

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

// 규칙 위반이 아닌 오류(할당, 참조)를 진단에 옮긴다.
Result<void> FailAnimationCompositionRead(AnimationCompositionDiagnostic* failure,
                                          ErrorCode error) noexcept;

// handles의 클립을 순서대로 읽어 clips에 붙이고, 목록에 없는 가산 기준 클립을 그 뒤에 붙인다.
// 진단의 index는 handles의 번호다. 기준 클립이면 그것을 쓰는 가산 클립의 번호다.
//
// 계약: clips는 비어 있다. 실패하면 clips의 내용은 정하지 않는다.
Result<void> ReadAnimationCompositionClips(ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           const Skeleton& skeleton,
                                           Span<const ObjectHandle> handles,
                                           Array<AnimationCompositionClip>& clips,
                                           AnimationCompositionDiagnostic* failure) noexcept;

// segments를 앞에서부터 빈틈 없이 out에 놓는다. 길이는 검증과 같은 순서로 더해 같은 값이 나온다.
//
// 계약: out에는 세그먼트가 없다. 세그먼트의 clip은 clips의 번호이고 배율의 곱은 0이 아니다.
Result<void> PlaceAnimationCompositionSegments(Span<const AnimationCompositionSegment> segments,
                                               Span<const AnimationCompositionClip> clips,
                                               AnimationCompositionTrack& out) noexcept;

} // namespace rocks::animation_composition_detail
