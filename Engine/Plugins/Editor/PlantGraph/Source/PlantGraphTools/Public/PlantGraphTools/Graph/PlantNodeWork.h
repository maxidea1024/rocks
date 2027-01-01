#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <PlantGraphTools/Graph/PlantValue.h>
#include <Task/WorkerScheduler.h>

namespace rocks::plant {

// 입력 핀에 이은 값 하나다.
struct PlantNodeInput {
    // 종류의 입력 핀 차례다.
    uint32 pin = 0;
    // 형식은 핀과 같고 비지 않았다.
    PlantValue value;
};

// 노드 계산 한 번의 입력과 알릴 것이다.
struct PlantNodeCall {
    // pin에 이은 값이다. 여럿이면 첫 값이고, 잇지 않은 선택 입력이면 null이다.
    const PlantValue* Find(uint32 pin) const noexcept {
        for (const PlantNodeInput& input : inputs) {
            if (input.pin == pin) {
                return &input.value;
            }
        }

        return nullptr;
    }

    Allocator& allocator;
    // 핀 차례다. 여럿을 받는 핀의 값들은 이어져 있다.
    Span<const PlantNodeInput> inputs;
    const CancelToken& cancel;
    // 경고다. 노드와 그래프는 계산기가 채운다.
    Array<PlantGraphProblem>& warnings;
    // 규칙을 어긴 뼈대를 냈을 때의 규칙이다.
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    // 일을 나눌 곳이다. 없으면 혼자 한다. 결과는 같다.
    WorkerScheduler* scheduler = nullptr;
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

    // 설정 노드가 값을 거는 곳들의 비트다. 같은 핀에 이은 둘의 비트가 겹치면 계획이 문제로 알린다.
    virtual uint32 Places() const noexcept {
        return 0;
    }

    // 설정이 가리키는 바깥 내용(메시)의 지문이다. 내용이 바뀌면 다시 계산하게 단계의 지문에 든다.
    virtual ContentHash OutsideHash() const noexcept {
        return {};
    }
};

} // namespace rocks::plant
