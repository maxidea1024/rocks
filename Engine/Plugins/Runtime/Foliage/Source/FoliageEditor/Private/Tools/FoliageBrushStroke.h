#pragma once

#include "FoliageToolInput.h"
#include "FoliageToolKind.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Stroke/FoliageStroke.h>

namespace rocks {

struct FoliageBrush;
class FoliagePaintType;
struct FoliageStrokeOutcome;
struct FoliageToolContext;

// 누른 때부터 뗄 때까지의 칠하기 하나다(Docs/Design/Foliage 11.7절): Paint, Reapply, Single, Erase.
// 눌려 있는 동안 Tick마다 한 번 찍고, 끝나면 되돌리기 하나가 남는다. 다 하지 못한 까닭은 획마다 한
// 번 알린다.
//
// 수명: context를 빌린다. 스레드: World의 게임 스레드 전용이다.
class FoliageBrushStroke {
public:
    explicit FoliageBrushStroke(FoliageToolContext& context) noexcept : context_(context) {
    }

    ~FoliageBrushStroke();

    FoliageBrushStroke(const FoliageBrushStroke&) = delete;
    FoliageBrushStroke& operator=(const FoliageBrushStroke&) = delete;

    bool IsActive() const noexcept {
        return stroke_.HasValue();
    }

    // 획을 열고 한 번 찍는다. 열지 못하면 까닭을 알리고 거짓이다.
    bool Begin(FoliageToolKind tool, const Ray<double>& ray,
               const FoliageToolInput& input) noexcept;

    // 붓이 움직였다. 찍는 것은 다음 Stamp다.
    void Move(const Ray<double>& ray, const FoliageToolInput& input) noexcept {
        ray_ = ray;
        input_ = input;
    }

    // 눌린 키만 바뀌었다. 압력은 그대로다.
    void SetHeld(const FoliageToolInput& input) noexcept;

    // 마지막 자리에 한 번 찍는다. 획이 끝나 있으면 아무것도 하지 않는다.
    void Stamp() noexcept;

    // 기록하고 끝낸다.
    void End() noexcept;

    // 모두 되돌리고 끝낸다.
    void Cancel() noexcept;

    // 하나를 놓는 획인지다.
    bool IsPlacingOne() const noexcept {
        return IsActive() && CurrentAction() == Action::PlaceOne;
    }

    // 획의 도중이면 그 획이다. 붓의 자리를 찾을 때 준다. 없으면 null이다.
    const FoliageStroke* Current() const noexcept {
        return stroke_.HasValue() ? &*stroke_ : nullptr;
    }

private:
    // 찍을 때마다 정한다. 칠하는 도중에 Shift를 누르고 뗄 수 있다. 하나씩 놓는 누름은 누른 때에
    // 정한다(fixedAction_).
    enum class Action : uint8 {
        Paint,
        PlaceOne,
        Erase,
        Reapply
    };

    Action CurrentAction() const noexcept;
    Result<void> StampAll(const FoliageBrush& brush) noexcept;
    // isLast면 아직 읽는 타입을 더 기다리지 않는다.
    Result<void> PlaceOnce(const FoliageBrush& brush, bool isLast) noexcept;
    Result<void> PlaceNext(const FoliageBrush& brush) noexcept;
    Result<void> PlaceEach(const FoliageBrush& brush, bool isLast) noexcept;
    Result<Optional<FoliageBrush>> FindBrush() const noexcept;
    void Note(const FoliageStrokeOutcome& outcome) noexcept;
    void NotifyOutcome() noexcept;
    // 오류로 그만둔다.
    void Abort(ErrorCode error) noexcept;

    FoliageToolContext& context_;
    Optional<FoliageStroke> stroke_;
    FoliageToolKind tool_ = FoliageToolKind::Paint;
    Ray<double> ray_{};
    FoliageToolInput input_;
    // 하나씩 놓는 도구로 눌렀으면 놓는지 지우는지다. 버튼보다 키를 먼저 떼어도 바뀌지 않는다.
    Optional<Action> fixedAction_;
    // 이번 누름에 하나씩 놓기를 했는지다.
    bool hasPlaced_ = false;
    // 하나라도 읽은 타입이 있었는지다.
    bool hadReadyType_ = false;
    usize refusedByLevel_ = 0;
    bool wasTruncated_ = false;
    bool waitedForMesh_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
