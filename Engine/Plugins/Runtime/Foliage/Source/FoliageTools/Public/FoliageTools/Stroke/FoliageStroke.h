#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <FoliageTools/Stroke/FoliageBrush.h>
#include <FoliageTools/Stroke/FoliagePaintSettings.h>
#include <FoliageTools/Stroke/FoliageStrokeOutcome.h>

namespace rocks {

class FoliageChangeSink;
class FoliageInstanceSearch;
class FoliagePaintType;
class World;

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

    // 기록하고 끝낸다. 바뀐 것이 있으면 참이다. 바뀐 것이 없으면 sink에 기록하지 않는다. 오류(모두
    // 되돌리고 끝난다): sink의 Prepare 오류.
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
