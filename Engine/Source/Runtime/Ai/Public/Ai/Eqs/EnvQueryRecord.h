#pragma once

#include <Ai/Eqs/EnvQueryTemplate.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EnvQueryItemType;
class EnvQueryRuntimeTest;
class World;

// 질의 하나의 사본이다(Docs/Design/AiRuntime 15.7.1절, UE FEnvQueryDebugData). 결과에서 버린 item과
// 시험마다의 값까지 있어서 왜 그 item을 골랐는지 볼 수 있다. EnvQueryManager가 끝난 질의의 것을
// 남기고, EnvQueryInstance::RecordSteps를 켠 질의는 단계마다 하나씩 준다. 만든 뒤에는 바뀌지
// 않는다.
//
// 시험 번호는 돈 차례의 번호다(에셋의 차례와 다를 수 있다).
//
// 사용 예:
//   Array<SharedPtr<const EnvQueryRecord>> records(allocator);
//   (void)manager.RecordsOf(pawn, records);
//   for (usize item = 0; item < records[0]->validCount; ++item) {
//       const float distance = records[0]->Value(item, 0);
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API EnvQueryRecord {
public:
    struct Item {
        // rawData 안 값의 자리다.
        int32 dataOffset = -1;
        float score = 0.0f;
        // 떨어진 시험이다. 유효한 item은 -1이다.
        int32 failedTest = -1;
        // 떨어질 때 시험이 낸 값이다. 참거짓 시험은 0이나 1이다. 값 없이 떨어졌으면 비었다.
        Optional<float> failedValue;
    };

    // 같은 주인의 같은 질의인지 가르는 값이다. 에셋에서 만든 질의는 template을 다시 만들어도 같다.
    struct Key {
        ObjectHandle owner;
        ObjectHandle asset;
        // 에셋이 없을 때만 채운다. 견주기만 한다.
        const EnvQueryTemplate* source = nullptr;

        bool operator==(const Key&) const noexcept = default;
    };

    EnvQueryRecord(Allocator& allocator, SharedPtr<const EnvQueryTemplate> source) noexcept;

    EnvQueryRecord(const EnvQueryRecord&) = delete;
    EnvQueryRecord& operator=(const EnvQueryRecord&) = delete;

    Key QueryKey() const noexcept;

    const EnvQueryTemplate::Option& Option() const noexcept;
    usize TestCount() const noexcept;
    // test는 TestCount()보다 작아야 한다.
    const EnvQueryRuntimeTest& Test(usize test) const noexcept;

    // 시험이 낸 값이다. EnvQuerySkippedItemValue면 건너뛴 것이다. 범위 밖이면 0이다.
    float Value(usize item, usize test) const noexcept;
    // 그 시험이 item에 준 점수다(정규화와 가중치 뒤). 범위 밖이면 0이다.
    float Score(usize item, usize test) const noexcept;

    // item의 자리다. 자리가 없는 형식이거나 item의 Actor가 사라졌으면 비었다.
    Optional<Vec3d> ItemLocation(World& world, usize item) const noexcept;
    // item 값의 글이다("(X=100,Y=0,Z=0)", "Guard").
    void DescribeItem(World& world, usize item, StringBuilderBase& out) const noexcept;

    const SharedPtr<const EnvQueryTemplate> query;
    ObjectHandle owner;
    int32 queryId = EnvQueryInvalidId;
    EnvQueryRunMode mode = EnvQueryRunMode::SingleResult;
    // 기록한 World 게임 시각(초)이다.
    double time = 0.0;
    // 마지막으로 돈 option이다(template 안 번호).
    usize option = 0;
    // 그 option에서 돈 시험의 수다. 0이면 item에 점수가 없다. 끝난 질의도 item이 모두 떨어지면
    // TestCount()보다 작다.
    usize testsRun = 0;
    // 하나를 고르는 질의다. 유효한 item이 있으면 0번이 고른 것이다.
    bool singleResult = false;
    // items 앞의 유효한 item 수다.
    usize validCount = 0;
    const EnvQueryItemType* itemType = nullptr;
    // 고른 하나, 나머지 유효한 item, 떨어진 item의 차례다. 끝난 질의는 유효한 item이 점수 차례이고,
    // 끝나기 전의 기록은 생성기가 낸 차례다. 하나를 고르는 질의가 마지막 필터를 돌리려고 점수로
    // 줄 세운 뒤면 점수 차례다.
    Array<Item> items;
    Array<uint8> rawData;
    // item마다 TestCount()개씩이다.
    Array<float> values;
    Array<float> scores;
};

} // namespace rocks
