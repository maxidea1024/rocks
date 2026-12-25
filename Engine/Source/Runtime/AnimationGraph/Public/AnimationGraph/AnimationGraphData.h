#pragma once

#include <AnimationGraph/AnimationGraphProgram.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Curves/TangentCurve.h>

namespace rocks {

// 그래프 에셋 하나를 재생하는 데 필요한 자료다(Docs/Design/AnimationGraph 13.2절). 에셋 객체를 쥐지
// 않으므로 작업 스레드가 읽을 수 있다. 만든 뒤 바꾸지 않고, 같은 그래프를 쓰는 캐릭터가 함께 쓴다.
//
// 에셋에서는 ReadAnimationGraphData로 만든다. 시험은 칸을 직접 채운다.
struct AnimationGraphData {
    explicit AnimationGraphData(Allocator& allocator) noexcept : curves(allocator) {
    }

    SharedPtr<const AnimationGraphProgram> program;
    // 에셋의 curves와 순서가 같은 사본이다.
    Array<TangentCurve> curves;
};

} // namespace rocks
