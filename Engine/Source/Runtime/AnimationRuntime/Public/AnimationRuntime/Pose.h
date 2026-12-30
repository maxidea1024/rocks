#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

class PoseSkeleton;

// 본 local pose 버퍼다(Docs/Design/AnimationRuntime 3.5절, UE FCompactPose 대응 — Rocks는 본 수
// 전체 길이). 번호는 PoseSkeleton 본 번호다.
//
// 칸 계약: 평가 목록(RequiredBones::Evaluate) 밖 칸은 늘 기준 local이다. Reset이 모든 칸을 기준
// local로 채우고, 평가 함수는 평가 목록 칸만 쓴다. 필요 본이 바뀌면(LOD 전환) Reset을 다시 부른다.
//
// 사용 예:
//   Pose pose(allocator);
//   if (auto reset = pose.Reset(skeleton); !reset) { ... }
//   ... // 클립 평가(AR2)가 bones.Evaluate() 칸을 쓴다
//   FillComponentSpace(skeleton, pose.Local(), bones.Component(), component.View());
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 동기화하지 않는다(worker 하나가 자기 pose를
// 쓴다).
class ROCKS_ANIMATIONRUNTIME_API Pose {
public:
    explicit Pose(Allocator& allocator) noexcept : local_(allocator) {
    }

    Pose(Pose&&) noexcept = default;
    Pose& operator=(Pose&&) noexcept = default;

    // 길이를 skeleton의 본 수로 맞추고 모든 칸을 기준 local로 채운다. 오류: 할당 실패(그때는
    // 그대로).
    Result<void> Reset(const PoseSkeleton& skeleton) noexcept;

    Span<Transform3f> Local() noexcept {
        return local_.View();
    }

    Span<const Transform3f> Local() const noexcept {
        return local_.View();
    }

private:
    Array<Transform3f> local_;
};

// bones의 본마다 local을 기준 local로 쓴다(UE FAnimationRuntime::FillWithRefPose). local은 본 수
// 길이여야 한다(ROCKS_ASSERT). 할당하지 않는다.
ROCKS_ANIMATIONRUNTIME_API void ResetToReferencePose(const PoseSkeleton& skeleton,
                                                     Span<const uint16> bones,
                                                     Span<Transform3f> local) noexcept;

// bones 순서대로 component[b] = MultiplyDiscardShear(local[b], component[부모])를 쓴다(루트는
// local — UE FillComponentSpaceTransforms). bones는 RequiredBones 목록처럼 오름차순·부모 포함이어야
// 한다. local·component는 본 수 길이여야 하고(ROCKS_ASSERT) 목록 밖 component 칸은 건드리지 않는다.
// 할당하지 않는다.
ROCKS_ANIMATIONRUNTIME_API void FillComponentSpace(const PoseSkeleton& skeleton,
                                                   Span<const Transform3f> local,
                                                   Span<const uint16> bones,
                                                   Span<Transform3f> component) noexcept;

} // namespace rocks
