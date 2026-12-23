#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainToolHit.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainTool;
class TerrainToolTarget;
class TerrainToolTransaction;

// 도구 누름 하나다(Docs/Design/Terrain 7.9.4절). 포인터 ray를 모아 두었다가 한 번에 적용하고, 앞
// 자리와 이어진 선분이 지나는 칸을 빠짐없이 도구에 준다. 지형을 벗어난 자리는 건너뛰고 다시
// 들어온 자리부터 새로 잇는다.
//
// 적용이 실패하면 이 누름이 바꾼 것을 모두 되돌리고 Error를 한 번 남긴다. 그 뒤의 자리는 버린다.
//
// 사용 예:
//   TerrainToolStroke stroke(target);
//   if (stroke.Begin(tool, *hit, brushSize)) {
//       stroke.AddRay(ray);   // 포인터가 움직일 때마다
//       stroke.Apply();       // 프레임마다
//       stroke.End();         // 놓을 때 — 남은 자리도 적용한다
//   }
//
// 게임 스레드 전용이다.
class TerrainToolStroke final {
public:
    explicit TerrainToolStroke(TerrainToolTarget& target) noexcept;
    ~TerrainToolStroke();

    TerrainToolStroke(const TerrainToolStroke&) = delete;
    TerrainToolStroke& operator=(const TerrainToolStroke&) = delete;

    // hit에서 시작하고 그 자리에 바로 적용한다. 진행 중이 아닐 때만 부른다(계약). 거짓이면 시작하지
    // 못했다(Error 로그). tool은 이 누름이 끝날 때까지 산다.
    bool Begin(TerrainTool& tool, const TerrainToolHit& hit, int32 brushSize) noexcept;

    bool IsActive() const noexcept {
        return tool_ != nullptr;
    }

    // 포인터가 지나간 자리를 모은다. 진행 중이 아니면 버린다.
    void AddRay(const Ray<double>& ray) noexcept;

    // Apply를 불러야 하는지다: 적용할 자리가 남았거나, 다른 쪽이 이 누름을 끝냈다.
    bool HasPending() const noexcept {
        return !rays_.IsEmpty() || isAbandoned_;
    }

    // 대상의 기록부가 id Transaction을 취소하거나 확정했다(알림 안에서 부른다). 이 누름의 것이고
    // 스스로 끝낸 것이 아니면 적어 두고, 다음 Apply, End, Cancel이 고른 것을 되돌린 뒤 조용히
    // 끝낸다. id는 기록부마다 따로 세므로 다른 기록부의 것을 주면 안 된다.
    void OnTransactionEnded(uint64 id) noexcept;

    // 모은 자리를 적용한다.
    void Apply() noexcept;
    // 남은 자리를 적용하고 확정한다.
    void End() noexcept;
    // 이 누름이 바꾼 것을 모두 되돌린다.
    void Cancel() noexcept;

private:
    // 다른 쪽이 끝낸 누름이면 치우고 참이다.
    bool FinishAbandoned() noexcept;
    // keys_의 겹치는 칸을 빼고 적용한 뒤 비운다.
    Result<void> ApplyKeys() noexcept;
    Result<void> AddSegment(const Vec2d& from, const Vec2d& to) noexcept;
    Result<void> ApplyPending() noexcept;
    void Fail(ErrorCode error) noexcept;
    void Clear() noexcept;

    TerrainToolTarget& target_;
    TerrainTool* tool_ = nullptr;
    UniquePtr<TerrainToolTransaction> transaction_;
    int32 brushSize_ = 1;
    Array<Ray<double>> rays_{TerrainAllocator()};
    // 마지막으로 적용한 자리다. 지형을 벗어났으면 비어 있다.
    Optional<Vec2d> last_;
    Array<IntVec2> keys_{TerrainAllocator()};
    Array<IntVec2> segment_{TerrainAllocator()};
    bool isAbandoned_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
