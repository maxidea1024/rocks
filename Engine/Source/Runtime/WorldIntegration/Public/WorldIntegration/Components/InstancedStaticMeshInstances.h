#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <RenderData/RenderInstancePayload.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstanceData.h>

namespace rocks {

// 한 번에 넣을 인스턴스 묶음이다(Docs/Design/EngineRuntime 43.12절 — UE AcceptPrebuiltTree의 입력에
// 대응). 워커에서 만들고 게임 스레드의 InstancedStaticMeshComponent::SetInstances에 넘긴다. 게임
// 스레드의 일은 배열을 옮겨 담는 것뿐이다.
//
// 사용 예(워커에서 풀 6만 포기를 놓고 게임 스레드에서 넣는다):
//   InstancedStaticMeshInstances grass(allocator);
//   auto assigned = grass.Assign(Move(placed), Array<float>(allocator), 0);
//   if (assigned) { assigned = grass.Prepare(seed, &meshBounds); }
//   ...
//   auto set = component.SetInstances(Move(grass));   // 게임 스레드
//
// 스레드: 한 스레드가 하나를 쓴다(다른 스레드로 넘길 수 있다).
//
// allocator: SetInstances 뒤에는 컴포넌트와 렌더 lane이 배열을 갖고 있다가 여기에 돌려준다. 그래서
// 여러 스레드에서 쓸 수 있고 컴포넌트와 렌더러보다 오래 사는 것이어야 한다(모듈의 기본 allocator).
// 작업의 임시 allocator를 주지 않는다.
class ROCKS_WORLDINTEGRATION_API InstancedStaticMeshInstances {
public:
    explicit InstancedStaticMeshInstances(Allocator& allocator) noexcept;

    // 인스턴스와 custom data(인스턴스마다 numCustomDataFloats개를 이어 붙인 것)를 담는다. 앞에
    // 준비한 값은 버린다. 배열의 allocator가 이 객체의 것이면 옮겨 담고, 다르면 복사한다.
    // 오류(이 객체도 넘긴 배열도 바뀌지 않는다): 무효 변환, 음수 개수, 어긋난 길이, 비유한 custom
    // data는 InvalidArgument, 복사의 할당 실패는 OutOfMemory다.
    Result<void> Assign(Array<InstancedStaticMeshInstanceData>&& instances,
                        Array<float>&& customData, int32 numCustomDataFloats) noexcept;

    // 인스턴스마다의 random(머티리얼의 PerInstanceRandom)을 직접 준다. 주지 않으면 seed와 번호로
    // 정해져, 하나를 지우면 뒤 인스턴스의 값이 모두 바뀐다. Assign 뒤, Prepare 앞에 부른다:
    // Assign은 앞에 준 random을, SetRandoms는 앞에 준비한 값을 버린다. 오류(바뀌지 않는다): 길이가
    // 인스턴스 수와 다르거나 0 이상 1 미만이 아닌 값이 있으면 InvalidArgument, 다른 allocator의
    // 배열을 복사하지 못하면 OutOfMemory다.
    //
    // 사용 예(식생이 식물마다 정해진 값을 준다):
    //   auto assigned = plants.Assign(Move(placed), Array<float>(allocator), 0);
    //   if (assigned) { assigned = plants.SetRandoms(Move(randoms)); }
    //   if (assigned) { assigned = plants.Prepare(0); }
    Result<void> SetRandoms(Array<float>&& randoms) noexcept;

    // 렌더러에 보낼 배열과 묶음 경계를 미리 만든다. 부르지 않아도 된다: 그때는 게임 스레드가
    // 만든다. randomSeed는 컴포넌트의 EffectiveRandomSeed와 같아야 쓰인다(다르면 게임 스레드가
    // 다시 만든다. SetRandoms로 준 random이 있으면 seed를 보지 않는다). meshBounds는 메시의
    // bounds다. 없거나 컴포넌트가 읽은 메시와 다르면 경계는 게임 스레드가 구한다. 오류: 할당
    // 실패(담은 인스턴스는 그대로다).
    Result<void> Prepare(int32 randomSeed, const ComponentBounds* meshBounds = nullptr) noexcept;

    int32 Count() const noexcept {
        return static_cast<int32>(instances_.Size());
    }

    int32 NumCustomDataFloats() const noexcept {
        return numCustomDataFloats_;
    }

    Span<const InstancedStaticMeshInstanceData> Instances() const noexcept {
        return instances_.View();
    }

    Span<const float> CustomData() const noexcept {
        return customData_.View();
    }

    // SetRandoms로 준 random이다. 주지 않았으면 비었다.
    Span<const float> Randoms() const noexcept {
        return randoms_.View();
    }

    // 인스턴스 scale의 절댓값 가운데 가장 큰 축이다(Assign이 구한다). 인스턴스가 없으면 0이다.
    float LargestScale() const noexcept {
        return largestScale_;
    }

    // Prepare가 만든 렌더 배열이다. 없으면 빈 포인터다.
    const SharedPtr<const render::RenderInstancePayload>& Payload() const noexcept {
        return payload_;
    }

    int32 PreparedSeed() const noexcept {
        return preparedSeed_;
    }

private:
    friend class InstancedStaticMeshComponent;

    Allocator* allocator_;
    Array<InstancedStaticMeshInstanceData> instances_;
    Array<float> customData_;
    Array<float> randoms_;
    int32 numCustomDataFloats_ = 0;
    float largestScale_ = 0.0f;
    SharedPtr<const render::RenderInstancePayload> payload_;
    int32 preparedSeed_ = 0;
    // 메시 bounds와, 그 상자를 인스턴스마다 옮겨 합친 컴포넌트 공간 bounds다.
    bool hasBounds_ = false;
    ComponentBounds meshBounds_;
    ComponentBounds localBounds_;
};

} // namespace rocks
