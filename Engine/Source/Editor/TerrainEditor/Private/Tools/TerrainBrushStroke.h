#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushEffect.h"
#include "TerrainBrushModifiers.h"
#include "TerrainToolHit.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/UniquePtr.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/World/TerrainPaintValues.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>

namespace rocks {

class TerrainToolTarget;
class TerrainToolTransaction;

// 붓 도구의 누름 하나다(Docs/Design/Terrain 8.9.3절 — UE FLandscapeToolBase). 포인터 ray가
// 맞힌 자리를 모아 두었다가 프레임마다 한 번에 적용한다. 무엇을 고치는지는 TerrainBrushEffect가
// 정한다. 지형을 벗어난 ray는 버린다. 누름 하나가 레벨의 undo 하나다.
//
// 적용이 실패하면 이 누름이 바꾼 것을 모두 되돌리고 Error를 한 번 남긴다. 그 뒤의 자리는 버린다.
//
// 사용 예:
//   TerrainBrushStroke stroke(target);
//   if (stroke.Begin(Move(effect), *hit, modifiers, values, paint, brush)) {
//       stroke.AddRay(ray, modifiers);          // 포인터가 움직일 때마다
//       stroke.Tick(seconds, true, modifiers);  // 프레임마다
//       stroke.End();                         // 놓을 때 — 남은 자리도 적용한다
//   }
//
// 수명: target을 빌린다. 게임 스레드 전용이다.
class TerrainBrushStroke final {
public:
    // 포인터가 이만큼(초) 멈춰 있으면 그 자리에 이어서 적용한다.
    static constexpr double StillSeconds = 0.25;
    // 누를 때와 놓을 때의 적용이 지난 것으로 보는 시간(초)이다. 잰 시간이 없다.
    static constexpr double PressSeconds = 1.0 / 60.0;

    explicit TerrainBrushStroke(TerrainToolTarget& target) noexcept;
    ~TerrainBrushStroke();

    TerrainBrushStroke(const TerrainBrushStroke&) = delete;
    TerrainBrushStroke& operator=(const TerrainBrushStroke&) = delete;

    // hit에서 시작하고 그 자리에 effect를 바로 적용한다. effect는 null이 아니다. 진행 중이 아닐
    // 때만 부른다(계약). 거짓이면 시작하지 못했다(Error 로그).
    bool Begin(UniquePtr<TerrainBrushEffect> effect, const TerrainToolHit& hit,
               const TerrainBrushModifiers& modifiers, const TerrainSculptValues& values,
               const TerrainPaintValues& paint, const TerrainStrokeBrush& brush) noexcept;

    bool IsActive() const noexcept {
        return effect_ != nullptr;
    }

    // 다음 적용부터 쓸 설정과 붓이다(TerrainBrushInput).
    void SetValues(const TerrainSculptValues& values, const TerrainPaintValues& paint,
                   const TerrainStrokeBrush& brush) noexcept {
        values_ = values;
        paint_ = paint;
        strokeBrush_ = brush;
    }

    // 포인터가 지나간 자리를 모은다. 진행 중이 아니면 버린다.
    void AddRay(const Ray<double>& ray, const TerrainBrushModifiers& modifiers) noexcept;

    // Tick이 할 일이 있는지다: 적용할 자리가 남았거나, 다른 쪽이 이 누름을 끝냈다.
    bool HasPending() const noexcept {
        return !positions_.IsEmpty() || isAbandoned_;
    }

    // 모은 자리를 적용한다. 모은 것이 없고 appliesWithoutMoving이면, 포인터가 StillSeconds 넘게
    // 멈춰 있을 때 마지막 자리에 적용한다. seconds는 앞 Tick에서 지난 시간이고 modifiers는 지금
    // 누르고 있는 키와 마지막 펜 압력이다.
    void Tick(double seconds, bool appliesWithoutMoving,
              const TerrainBrushModifiers& modifiers) noexcept;

    // 대상의 기록부가 id Transaction을 취소하거나 확정했다(알림 안에서 부른다). 이 누름의 것이고
    // 스스로 끝낸 것이 아니면 다음 Tick, End, Cancel이 조용히 끝낸다. id는 기록부마다 따로 세므로
    // 다른 기록부의 것을 주면 안 된다.
    void OnTransactionEnded(uint64 id) noexcept;

    // 남은 자리를 적용하고 확정한다. appliesPending이 거짓이면 남은 자리를 버리고 이미 적용한
    // 것만 확정한다(누르는 동안 고칠 수 없게 된 때).
    void End(bool appliesPending = true) noexcept;
    // 이 누름이 바꾼 것을 모두 되돌린다.
    void Cancel() noexcept;

private:
    void Add(const Vec2d& position, const TerrainBrushModifiers& modifiers) noexcept;
    void Apply(double seconds) noexcept;
    // 다른 쪽이 끝낸 누름이면 치우고 참이다.
    bool FinishAbandoned() noexcept;
    void Fail(ErrorCode error) noexcept;
    void Clear() noexcept;

    TerrainToolTarget& target_;
    // 둘은 진행 중일 때만 있다.
    UniquePtr<TerrainBrushEffect> effect_;
    UniquePtr<TerrainToolTransaction> transaction_;
    TerrainSculptValues values_;
    TerrainPaintValues paint_;
    TerrainStrokeBrush strokeBrush_;
    // 아직 적용하지 않은 자리다.
    Array<TerrainBrushPosition> positions_{TerrainAllocator()};
    // 마지막으로 맞힌 자리와 그 뒤로 지난 시간(초)이다.
    Vec2d last_{};
    double stillSeconds_ = 0.0;
    bool isAbandoned_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
