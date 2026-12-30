#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

class AnimationAttributeSet;
class CurveSet;
struct SkinnedMeshShared;

// 스켈레탈 메시가 지금 보이는 자세다(SkeletalMeshComponent::PoseView). 다른 메시가 이 메시를
// 따라갈 때 읽는다. 가리키는 것은 메시가 자세를 다시 쓰거나 바뀔 때까지 유효하다.
struct SkeletalMeshPoseView {
    // 비어 있으면 메시를 아직 읽지 못했다. 나머지도 비어 있다.
    SharedPtr<const SkinnedMeshShared> mesh;
    // 본마다의 component 공간 변환이다.
    Span<const Transform3f> component;
    // component에 이번 LOD의 값이 있는 본이다(오름차순). 비어 있으면 모든 본에 있다.
    Span<const uint16> evaluated;
    // 자세와 함께 평가한 커브다. 없으면 nullptr이다.
    const CurveSet* curves = nullptr;
    // 자세와 함께 평가한 애니메이션 속성이다. 본 번호는 mesh의 것이다. 없으면 nullptr이다. 다른
    // 메시의 자세를 따르는 메시에도 없다. 본이 달라서 그 메시에서 읽어야 한다.
    const AnimationAttributeSet* attributes = nullptr;

    bool IsReady() const noexcept {
        return static_cast<bool>(mesh);
    }
};

} // namespace rocks
