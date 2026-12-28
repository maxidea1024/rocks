#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/RetargetCurve.h>
#include <PoseRetarget/RetargetCurveMap.h>

namespace rocks {

// 원본의 커브 가운데 대상에 넘길 것이다(Docs/Design/PoseRetarget 4.4절 — UE
// FIKRetargetCurveRemapOpSettings). 표정이나 음악 신호처럼 pose가 아닌 값을 옮긴다.
ROCKS_STRUCT()
struct RetargetCurveOutput {
    ROCKS_GENERATED_BODY()

    explicit RetargetCurveOutput(Allocator& allocator) noexcept : maps(allocator) {
    }

    // 모든 커브를 같은 이름으로 넘긴다.
    ROCKS_PROPERTY(Edit, Category = "Curves") bool copiesSource = false;
    // 이름을 바꿔 넘기는 커브다. copiesSource로 넘기는 같은 이름의 커브보다 이긴다. 같은 target을
    // 두 번 적으면 앞의 것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Curves") Array<RetargetCurveMap> maps;
};

// maps의 index번째 줄이 쓰이는지다. 두 이름이 모두 있고, 쓰이는 앞의 줄이 같은 target을 적지
// 않았어야 한다. 클립을 만드는 도구도 같은 규칙을 쓴다.
ROCKS_POSERETARGET_API bool IsUsedRetargetCurveMap(Span<const RetargetCurveMap> maps,
                                                   usize index) noexcept;

// 이번 프레임의 원본 커브 source에서 대상에 넘길 것을 out에 담는다. out은 비우고 다시 채운다.
// source에는 원본의 커브만 준다. RetargetInput::curves에는 대상의 커브도 섞여 있어 쓰면 안 된다.
// 이름이 같은 커브가 둘이면 앞의 것이다. source에 없는 커브의 줄과 유한하지 않은 값은 넘기지
// 않는다. out이 이미 큰 만큼은 할당하지 않는다. 오류: OutOfMemory. 그때 out은 일부만 담고 있다.
//
//   Array<RetargetCurve> curves(allocator);            // 캐릭터마다 두고 다시 쓴다
//   if (MapRetargetCurves(retarget.curves, sourceCurves, curves)) { ... }
ROCKS_POSERETARGET_API Result<void> MapRetargetCurves(const RetargetCurveOutput& output,
                                                      Span<const RetargetCurve> source,
                                                      Array<RetargetCurve>& out) noexcept;

} // namespace rocks
