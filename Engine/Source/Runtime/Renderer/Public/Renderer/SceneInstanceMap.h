#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/SceneInstance.h>

namespace rocks::render {

// 인스턴스(장면 행, 자리)마다 번호 하나를 기억하는 테이블이다(Docs/Design/Renderer 55.5절 RSI3b).
// 자리가 하나인 행은 값을 행 칸에 바로 두므로 낱개 물체만 있는 장면은 uint32 배열 하나와 거의 같다.
//
// 사용 예:
//   (void)objects.Open(row, group->SlotCount());     // 처음이거나 자리가 늘었을 때
//   objects.Set(SceneInstance{row, slot}, number);
//   const uint32 number = objects.Get(SceneInstance{row, slot});
//   objects.Close(row);
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
class ROCKS_RENDERER_API SceneInstanceMap {
public:
    // 번호가 없다는 마커다.
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    explicit SceneInstanceMap(Allocator& allocator) noexcept;

    // row에 자리 slots개를 연다. 이미 연 행은 자리를 늘리고 있던 번호를 지킨다(줄이지 않는다). 새
    // 자리는 None이다. slots가 0이면 아무 일도 없다. 오류: 할당 실패, 자리 합이 uint32를 넘으면
    // CapacityExceeded(모두 그대로).
    Result<void> Open(uint32 row, uint32 slots) noexcept;

    // row의 번호를 모두 잊는다. 할당하지 않는다.
    void Close(uint32 row) noexcept;

    // 모두 잊는다. 용량은 남긴다.
    void Clear() noexcept;

    // 연 자리 수다(열지 않았으면 0).
    uint32 SlotCount(uint32 row) const noexcept {
        return row < rows_.Size() ? rows_[row].count : 0;
    }

    // 인스턴스의 번호다. 열지 않은 자리도 None이다.
    uint32 Get(const SceneInstance& instance) const noexcept;

    // 연 자리의 번호를 바꾼다. 열지 않은 자리는 무시한다.
    void Set(const SceneInstance& instance, uint32 number) noexcept;

private:
    // 자리가 하나면 value가 번호이고, 여럿이면 numbers_의 첫 칸이다.
    struct Row {
        uint32 value = None;
        uint32 count = 0;
    };

    Allocator* allocator_;
    Array<Row> rows_;
    Array<uint32> numbers_;
    ElementRangeAllocator ranges_;
};

} // namespace rocks::render
