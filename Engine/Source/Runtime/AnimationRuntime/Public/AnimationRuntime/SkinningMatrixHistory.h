#pragma once

#include <AnimationRuntime/SkinningMatrix.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

// skinning 행렬의 현재·이전 프레임이다(Docs/Design/AnimationRuntime 9.2.1절, UE
// FSkeletalMeshObjectGPUSkin 이전 bone buffer·revision·CopyPreviousTransforms). 렌더러는 velocity에
// 이전을 쓴다(RenderBase R18 — 같은 버퍼의 다른 구간). 이전은 바로 앞 프레임(frame − 1)에 같은
// 배치(layoutKey — 메시·LOD bone map 식별)와 같은 본 수로 만든 현재일 때만 쓰고, 아니면 이번 현재로
// 채운다.
//
// 사용 예(프레임마다):
//   if (auto begun = history.BeginFrame(lod.boneMap.Size(), layoutKey, frame); !begun) {
//       return begun;
//   }
//   ComputeSkinningMatrices(skeleton, component, inverseBind, lod.boneMap.View(), {},
//                           history.Current());
//   history.EndFrame();
//
// 수명: allocator는 이 객체보다 오래 산다. 스레드: 한 스레드에서만 쓴다.
class ROCKS_ANIMATIONRUNTIME_API SkinningMatrixHistory {
public:
    explicit SkinningMatrixHistory(Allocator& allocator) noexcept;

    // 지난 현재를 이전으로 돌리고 현재를 boneCount 칸으로 둔다. 첫 프레임, 본 수·layoutKey가 지난
    // 프레임과 다름, frame이 지난 frame + 1이 아님(건너뛴 프레임 — UE revision 차이), 무효 요청 중
    // 하나면 이전은 EndFrame에서 현재로 채운다. 할당 실패면 그 오류이고 현재·이전·표지는 그대로다.
    Result<void> BeginFrame(uint32 boneCount, uint64 layoutKey, uint64 frame) noexcept;

    // 이전이 쓸 수 없으면 현재를 이전으로 복사하고 무효 요청을 지운다(할당하지 않는다 —
    // BeginFrame이 용량을 잡았다).
    void EndFrame() noexcept;

    // 다음 EndFrame까지의 이전을 현재로 한다(순간 이동·재생 시작 — UE bForceRefPose 등).
    // BeginFrame 전·뒤 어느 때 불러도 그 프레임에 적용된다.
    void InvalidatePrevious() noexcept {
        invalidateRequested_ = true;
        previousValid_ = false;
    }

    // 이번 프레임의 이전을 다시 쓸 Span이다(9.2.1절 — UE UpdatePrevious: 이전 pose로 이전 행렬을
    // 다시 계산할 때). BeginFrame과 EndFrame 사이에서만 부른다(계약 — assert). 이전을 현재 길이로
    // 맞추고(할당 없음) 쓸 수 있다고 표시해 EndFrame이 현재로 덮지 않는다. 무효 요청이 있으면 빈
    // Span이다(이전 = 현재가 이긴다).
    //
    // 사용 예:
    //   Span<SkinningMatrix> previous = history.RewritePrevious();
    //   if (!previous.IsEmpty()) {
    //       ComputeSkinningMatrices(skeleton, previousComponent, inverseBind, boneMap,
    //                               previousVisibility, previous);
    //   }
    Span<SkinningMatrix> RewritePrevious() noexcept;

    // 끝낸 프레임을 같은 프레임에 다시 연다(9.2.1절 — 한 프레임 두 번째 갱신). 호출자는 Current()를
    // 다시 채우고 EndFrame을 부른다. 이번 이전이 현재 복사였거나(이어지지 않은 프레임) 그 뒤 무효
    // 요청이 왔으면 EndFrame이 다시 쓴 현재로 이전을 채운다(UE DuplicateCurrentToPrevious). 이어진
    // 이전은 그대로다. EndFrame 뒤·다음 BeginFrame 전에만 부른다(계약 — assert).
    //
    // 사용 예:
    //   history.ReopenFrame();
    //   ComputeSkinningMatrices(skeleton, component, inverseBind, boneMap, {}, history.Current());
    //   history.EndFrame();
    void ReopenFrame() noexcept;

    // 현재·이전을 비우고 첫 프레임 전으로 돌린다(메시 교체 — 옛 메시 행렬을 남기지 않는다).
    // BeginFrame과 EndFrame 사이에서는 부르지 않는다(계약 — assert).
    void Clear() noexcept;

    Span<SkinningMatrix> Current() noexcept {
        return current_.View();
    }

    Span<const SkinningMatrix> Current() const noexcept {
        return current_.View();
    }

    Span<const SkinningMatrix> Previous() const noexcept {
        return previous_.View();
    }

    // Previous()가 지난 프레임의 값이 아니라 끝낸 프레임의 현재를 복사한 것인가다. 끝낸 프레임이
    // 없으면 거짓이다.
    bool IsPreviousCopied() const noexcept {
        return previousCopied_;
    }

private:
    Array<SkinningMatrix> current_;
    Array<SkinningMatrix> previous_;
    uint64 layoutKey_ = 0;
    uint64 frame_ = 0;
    bool previousValid_ = false;
    bool invalidateRequested_ = false;
    bool hasFrame_ = false;
    bool inFrame_ = false;
    // 마지막 EndFrame이 이전을 현재로 채웠는지다(ReopenFrame이 다시 채울지 정한다).
    bool previousCopied_ = false;
};

} // namespace rocks
