#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// 밖에서 받은 자세를 보이는 동안의 값이다(SkeletalMeshComponent::DebugShowPose — Docs/Design/
// AnimationGraph 26.6절). 본의 자세는 컴포넌트의 component 공간에 바로 쓰므로 여기 두지 않는다.
// 에디터 데이터가 있는 빌드에서만 만든다.
struct SkeletalMeshDebugPose {
    explicit SkeletalMeshDebugPose(Allocator& allocator) noexcept : morphs(allocator) {
    }

    // lod의 morph target 차례다. Tick이 morph의 가중을 다시 쓸 때 읽는다.
    Array<float> morphs;
    int32 lod = 0;
};

} // namespace rocks
