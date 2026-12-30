#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

namespace animation_runtime_detail {
struct PerBoneBlendScratchAccess;
} // namespace animation_runtime_detail

// BlendPosesPerBoneFilter의 작업 버퍼다(Docs/Design/AnimationRuntime 7.9.4절 — mesh·root 공간
// 섞기의 원본·대상·섞인 회전·scale, 본 수 길이). 처음 쓸 때 크기를 잡고 그 뒤에는 다시 쓴다.
//
// 사용 예:
//   PerBoneBlendScratch scratch(allocator);   // 노드·컴포넌트가 들고 매 프레임 넘긴다
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 한 번에 한 호출만 쓴다.
class ROCKS_ANIMATIONRUNTIME_API PerBoneBlendScratch {
public:
    explicit PerBoneBlendScratch(Allocator& allocator) noexcept
        : sourceRotations_(allocator), targetRotations_(allocator), blendRotations_(allocator),
          sourceScales_(allocator), targetScales_(allocator), blendScales_(allocator) {
    }

    PerBoneBlendScratch(PerBoneBlendScratch&&) noexcept = default;
    PerBoneBlendScratch& operator=(PerBoneBlendScratch&&) noexcept = default;

private:
    friend struct animation_runtime_detail::PerBoneBlendScratchAccess;

    Array<Quat> sourceRotations_;
    Array<Quat> targetRotations_;
    Array<Quat> blendRotations_;
    Array<Vec3> sourceScales_;
    Array<Vec3> targetScales_;
    Array<Vec3> blendScales_;
};

} // namespace rocks
