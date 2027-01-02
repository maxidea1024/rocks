#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <FoliageTools/Stroke/FoliageBrush.h>
#include <FoliageTools/Stroke/FoliagePaintSettings.h>
#include <FoliageTools/Stroke/FoliageStrokeOutcome.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class FoliageChangeSink;
class FoliageInstanceSearch;
class FoliagePaintType;
class World;
struct FoliageInstanceKey;
struct FoliageSpawnDifference;
struct FoliageSpawnedVolume;

// 단추를 누른 때부터 뗄 때까지의 획 하나다(Docs/Design/Foliage 9.7절). 붓이 움직일 때마다 함수
// 하나를 부르고 Finish나 Cancel로 끝낸다. 끝내지 않고 없애면 취소다.
//
// 식생은 바로 바뀌고 다음 World Tick에 보인다. 되돌리기 기록은 Finish가 한 번에 한다. 붓을 여러 번
// 찍어도 밀도를 넘지 않는다. 한 번에 다 차지 않는 칠하기는 다시 찍으면 채워진다.
//
// 사용 예:
//   auto stroke = FoliageStroke::Begin(world, sink, search, Move(settings), seed);
//   if (!stroke) { return Result<void>::Failure(stroke.Error()); }
//   while (dragging) {
//       auto painted = stroke.Value().Paint(grass, brush);
//       if (!painted) { return Result<void>::Failure(painted.Error()); } // 없앨 때 취소된다
//   }
//   auto changed = stroke.Value().Finish();
//
// 모든 함수의 오류: 이미 끝난 획 WrongContext, sink의 CheckRecording 오류(고친 것을 되돌리고 획이
// 끝난다), 할당 실패. 할당에 실패한 함수는 일부만 했을 수 있다. 한 것은 모두 획의 기록에 있으므로
// Cancel이 되돌린다.
//
// 수명: world, sink, search를 빌린다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageStroke {
public:
    // 한 번 찍을 때 뽑는 후보의 최대 수다.
    static constexpr usize MaxCandidates = 100000;
    // 한 번 채울 때 놓을 수 있는 최대 수다.
    static constexpr uint32 MaxFillInstances = 2097152;

    // 같은 seed와 같은 붓은 같은 식생을 놓는다. 오류: settings의 gridSize가 FoliageSettings의 범위
    // 밖 InvalidArgument, 할당 실패.
    static Result<FoliageStroke> Begin(World& world, FoliageChangeSink& sink,
                                       FoliageInstanceSearch& search,
                                       FoliagePaintSettings&& settings, uint64 seed) noexcept;

    FoliageStroke(FoliageStroke&& other) noexcept;
    FoliageStroke& operator=(FoliageStroke&&) = delete;
    FoliageStroke(const FoliageStroke&) = delete;
    FoliageStroke& operator=(const FoliageStroke&) = delete;
    ~FoliageStroke() noexcept;

    // 붓 안의 type이 밀도에 모자라면 채운다. 오류: 붓의 값이 유한하지 않거나 반지름이 0 이하
    // InvalidArgument.
    Result<FoliageStrokeOutcome> Paint(const FoliagePaintType& type,
                                       const FoliageBrush& brush) noexcept;

    // 붓의 가운데에 하나를 놓는다. 밀도와 누르는 힘은 보지 않는다. 규칙에 맞지 않으면 added가
    // 0이다. 반지름은 쓰지 않는다. 오류: 붓의 값이 유한하지 않음 InvalidArgument.
    Result<FoliageStrokeOutcome> PlaceOne(const FoliagePaintType& type,
                                          const FoliageBrush& brush) noexcept;

    // 붓 안의 type을 지우기 밀도만큼만 남기고 지운다. 면 필터가 받지 않는 바닥의 것은 지우지
    // 않는다. 오류: Paint와 같다.
    Result<FoliageStrokeOutcome> Erase(const FoliagePaintType& type,
                                       const FoliageBrush& brush) noexcept;

    // 붓 안에 이미 놓은 type에 에셋의 Reapply 범주에서 켠 항목을 다시 적용한다: 먼저 밀도, 그다음
    // 식생마다의 값이다. 한 획에서 같은 식생은 한 번만 고치고, 이 획이 놓은 것은 고치지 않는다. 면
    // 필터는 밀도에만 듣는다. 오류: Paint와 같다.
    Result<FoliageStrokeOutcome> Reapply(const FoliagePaintType& type,
                                         const FoliageBrush& brush) noexcept;

    // Fill이 놓을 수의 어림이다. 색, 높이, radius, 충돌에서 떨어질 것까지 센다. 수가 크면 부르는
    // 쪽이 먼저 묻는다. 오류: 아직 읽는 중인 메시가 있음 NotReady, Actor가 이 World에 없음,
    // 할당 실패.
    Result<uint64> EstimateFill(const FoliagePaintType& type, ObjectHandle actor) noexcept;

    // actor의 정적 메시 표면을 type으로 채운다(UE Foliage 모드의 Fill). 충돌이 없는 메시도 채우고,
    // 이미 있는 수와 견주지 않으므로 다시 부르면 더 는다. 지형 layer와 평균 법선은 보지 않는다.
    // 정점이 메모리에 없는 메시는 Warning을 남기고 지나간다. 오류(아무것도 놓지 않는다):
    // EstimateFill의 오류, 어림한 수가 MaxFillInstances나 장치의 장면 한도를 넘음
    // CapacityExceeded.
    Result<FoliageStrokeOutcome> Fill(const FoliagePaintType& type, ObjectHandle actor) noexcept;

    // actor의 컴포넌트를 바닥으로 삼은 type을 모두 지운다. 오류: World에 FoliageWorldSubsystem이
    // 없음 DependencyFailed.
    Result<FoliageStrokeOutcome> EraseOnActor(const FoliagePaintType& type,
                                              ObjectHandle actor) noexcept;

    // volumes가 심은 식생을 difference만큼 바꾼다(절차 배치). difference는 같은 volumes로 방금 구한
    // 것이어야 하고, 이 획의 settings와 gridSize, runtimeGrid, worldLayers가 같아야 한다. 오류:
    // difference의 번호가 틀림 InvalidArgument, 그 밖의 오류면 일부만 바꾸었을 수 있다.
    Result<FoliageStrokeOutcome> Replace(Span<const FoliageSpawnedVolume> volumes,
                                         const FoliageSpawnDifference& difference) noexcept;

    // 이 획이 놓은 식생인지다. 끝난 획이면 거짓이다.
    //
    // 예: 붓의 자리를 찾을 때 이 획이 놓은 나무를 지나가, 붓이 나무를 타고 오르지 않게 한다.
    bool HasPlaced(const FoliageInstanceKey& key) const noexcept;

    // 기록하고 끝낸다. 바뀐 것이 있으면 참이다. 바뀐 것이 없으면 sink에 기록하지 않는다. 오류(모두
    // 되돌리고 끝난다): sink의 Prepare, SpawnActors, DestroyActors 오류.
    Result<bool> Finish() noexcept;

    // 바꾼 것을 모두 되돌리고 끝낸다. 끝난 획이면 아무것도 하지 않는다.
    void Cancel() noexcept;

private:
    struct State;

    explicit FoliageStroke(UniquePtr<State>&& state) noexcept;

    // 고치기 전마다 부른다. 기록할 수 없게 되었으면 획을 취소한다.
    Result<void> CheckOpen() noexcept;

    // 끝난 획이면 비어 있다.
    UniquePtr<State> state_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
