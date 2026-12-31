#pragma once

#include <AnimationRuntime/CurveSet.h>
#include <AnimationRuntime/CurveValue.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

// SkeletalMeshComponent의 커브를 편집기가 덮은 값이다(Docs/Design/AnimationGraph 27.6절). 재생이
// 계산한 커브는 그대로 두고 덮은 사본을 따로 만든다. 관성 블렌드가 덮은 값에서 시작하지 않게 한다.
// 에디터 데이터가 있는 빌드에서만 만든다.
struct SkeletalMeshDebugCurves {
    explicit SkeletalMeshDebugCurves(Allocator& allocator) noexcept;

    // animated에 values를 덮어 shown을 만든다. 오류: 할당 실패. 그때 shown은 그대로다.
    Result<void> Show(const CurveSet& animated) noexcept;

    // 덮을 값이다. 이름이 겹치지 않는다.
    Array<CurveValue> values;
    // morph와 PoseView가 읽는 커브다.
    CurveSet shown;
};

} // namespace rocks
