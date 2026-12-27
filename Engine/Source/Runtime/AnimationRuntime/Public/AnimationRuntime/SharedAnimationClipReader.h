#pragma once

#include <Animation/AnimationDiagnostic.h>
#include <AnimationRuntime/SharedAnimationClip.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

class Skeleton;

// 클립 하나를 읽지 못한 까닭이다.
struct SharedAnimationClipFailure {
    // issue가 None이면 클립의 규칙이 아니라 할당이나 참조의 오류다.
    ClipDiagnostic clip;
    // 클립 목록의 번호다. 기준 클립이면 그것을 쓰는 가산 클립의 번호다.
    uint32 index = 0;
};

// handles의 클립을 순서대로 읽어 clips에 붙이고, 목록에 없는 가산 기준 클립을 그 뒤에 붙인다.
// 컴포지션(Docs/Design/AnimationComposition 4.5절), 애니메이션 블렌드(Docs/Design/AnimationBlend
// 3.3절), 애니메이션 그래프(Docs/Design/AnimationGraph 14.2절)의 재생 자료가 쓴다.
//
// 오류: ReadAnimationClipData의 오류(failure를 채운다), 참조의 오류, 할당 실패. 실패하면 clips의
// 내용은 정하지 않는다. 계약: clips는 비어 있다. 스레드: registry의 소유 스레드.
ROCKS_ANIMATIONRUNTIME_API Result<void>
ReadSharedAnimationClips(ObjectRegistry& registry, const ObjectAccessContext& access,
                         const Skeleton& skeleton, Span<const ObjectHandle> handles,
                         Array<SharedAnimationClip>& clips,
                         SharedAnimationClipFailure& failure) noexcept;

} // namespace rocks
