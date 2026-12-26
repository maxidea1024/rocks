#pragma once

#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <AnimationRuntime/SharedAnimationClip.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Curves/TangentCurve.h>
#include <Object/AssetId.h>

namespace rocks {

// 그래프 에셋 하나를 재생하는 데 필요한 자료다(Docs/Design/AnimationGraph 14.2절). 에셋 객체를 쥐지
// 않으므로 작업 스레드가 읽을 수 있다. 만든 뒤 바꾸지 않고, 같은 그래프를 쓰는 캐릭터가 함께 쓴다.
//
// 에셋에서는 ReadAnimationGraphData로 만든다. 시험은 칸을 직접 채운다. 메시와 묶을 때는
// BindAnimationGraph를 쓴다.
struct AnimationGraphData {
    explicit AnimationGraphData(Allocator& allocator) noexcept
        : clips(allocator), blends(allocator), curves(allocator), graphs(allocator) {
    }

    // 자료를 읽은 그래프 에셋이다. 로그에 쓴다.
    AssetId asset;

    // 스켈레톤의 대표 에셋 id다. 메시의 스켈레톤과 같아야 재생할 수 있다.
    AssetId skeleton;

    SharedPtr<const AnimationGraphProgram> program;
    // 에셋의 clips가 같은 순서로 있고, 거기에 없는 가산 기준 클립이 뒤에 붙는다.
    Array<SharedAnimationClip> clips;
    // 에셋의 blends와 순서가 같다.
    Array<SharedPtr<const AnimationBlendData>> blends;
    // 에셋의 curves와 순서가 같은 사본이다.
    Array<TangentCurve> curves;
    // 에셋의 graphs와 순서가 같은, 불린 그래프의 자료다. 같은 그래프는 자료 하나를 함께 쓴다.
    Array<SharedPtr<const AnimationGraphData>> graphs;
};

} // namespace rocks
