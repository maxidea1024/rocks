#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <PlantGraphTools/Graph/PlantValue.h>

namespace rocks::plant {

// 노드 계산 한 번의 입력과 알릴 것이다.
struct PlantNodeCall {
    Allocator& allocator;
    // 종류의 입력 핀 차례다. 형식은 핀과 같고 비지 않았다.
    Span<const PlantValue> inputs;
    const CancelToken& cancel;
    // 경고다. 노드와 그래프는 계산기가 채운다.
    Array<PlantGraphProblem>& warnings;
    // 규칙을 어긴 뼈대를 냈을 때의 규칙이다.
    PlantSkeletonFault fault = PlantSkeletonFault::None;
};

// 노드 하나의 설정과 계산이다(Docs/Design/Foliage 15.5절). 계획이 문서에서 읽어 만들고, 계산기가
// 아무 스레드에서나 부른다. 설정은 만든 뒤 바뀌지 않는다.
//
// 오류: 성장 자료가 없으면 NotReady, 규칙을 어긴 결과면 InvalidArgument와 call.fault, 취소면
// Cancelled, 할당 실패.
class PlantNodeWork {
public:
    virtual ~PlantNodeWork() noexcept = default;

    virtual Result<PlantValue> Run(PlantNodeCall& call) const noexcept = 0;
};

} // namespace rocks::plant
