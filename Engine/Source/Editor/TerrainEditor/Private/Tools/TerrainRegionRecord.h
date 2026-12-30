#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainSelection;

// 선택 영역 편집 하나가 건드린 칸의 "반대쪽" 값이다(Docs/Design/Terrain 8.9.6절). 편집한 뒤에는 앞
// 값이고, undo하면 맞바꾸어 뒤 값이 된다. 오래 끌어도 건드린 칸마다 한 벌이다.
//
// 편집하는 쪽(붓)과 undo 단계(TerrainRegionStep)가 함께 쥔다. 단계를 기록한 뒤에도 Transaction이
// 열려 있는 동안 칸을 더한다.
//
// 사용 예:
//   TerrainRegionRecord record(selection.ComponentSizeQuads());
//   (void)record.CaptureRect(selection, min, last);           // 쓰기 전에
//   (void)selection.WriteRegion(min, last, values);
//   (void)record.Apply(selection, true);                      // undo
//   (void)record.Apply(selection, false);                     // redo
//
// 게임 스레드 전용이다.
class TerrainRegionRecord final {
public:
    // componentSizeQuads는 칸 한 변의 정점 수다.
    explicit TerrainRegionRecord(int32 componentSizeQuads) noexcept : quads_(componentSizeQuads) {
    }

    TerrainRegionRecord(const TerrainRegionRecord&) = delete;
    TerrainRegionRecord& operator=(const TerrainRegionRecord&) = delete;

    // 정점 사각형 [min, last](양 끝 포함)이 걸친 칸 가운데 아직 없는 것의 지금 값을 잡는다.
    // undo하지 않은 동안에만 부른다(계약). 오류: 할당 실패 OutOfMemory. 그 전에 잡은 칸은 남는다.
    Result<void> CaptureRect(const TerrainSelection& selection, IntVec2 min, IntVec2 last) noexcept;
    Result<void> CaptureTile(const TerrainSelection& selection, IntVec2 key) noexcept;

    // 모든 칸을 앞 값(isUndone이 참)이나 뒤 값으로 옮긴다. 이미 그쪽인 칸은 그대로다. 칸의 크기가
    // 달라졌으면 아무것도 하지 않는다. 옮긴 칸의 수를 돌려준다. 오류: 할당 실패 OutOfMemory. 남은
    // 칸은 다시 부르면 옮긴다.
    Result<usize> Apply(TerrainSelection& selection, bool isUndone) noexcept;

    // 쥔 값의 byte 수다.
    usize Bytes() const noexcept;

private:
    struct Tile {
        IntVec2 key;
        // 비면 모두 0이다.
        Array<float> values;
        // 지금 선택이 앞 값이고 values가 뒤 값이다.
        bool isUndone = false;
    };

    int32 quads_;
    // 묶은 key(TerrainComponentKeys::Pack)로 찾는다.
    HashMap<uint64, Tile> tiles_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
