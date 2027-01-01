#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainHeightsArea.h>

namespace rocks {

// 여러 번의 병합이 바꾼 바닥(높이와 구멍)을 지형과 component마다 모은다(Docs/Design/Terrain 6.7절).
// TerrainWorldMergeOptions::heightChanges로 넘기면 병합이 적고, 모은 쪽이 한 번에 알린다.
//
// component마다 처음 바뀌기 전의 값과 마지막 값의 해시를 함께 적는다. 고쳤다가 제자리로 돌아온
// component(끌다가 취소한 획)는 AppendAreas가 뺀다.
//
// 사용 예:
//   TerrainHeightChanges changes;
//   options.heightChanges = &changes;
//   ... TerrainWorldMerge::Process를 여러 번 ...
//   Array<TerrainHeightsArea> areas(TerrainAllocator());
//   for (usize index = 0; index < changes.TerrainCount(); ++index) {
//       areas.Clear();
//       if (changes.AppendAreas(index, areas) && !areas.IsEmpty()) {
//           ... changes.TerrainAt(index)의 areas가 바뀌었다 ...
//       }
//   }
//
// 이동만 된다. 이동한 원본은 비고 다시 쓸 수 있다. 내부 동기화가 없다.
class ROCKS_TERRAINTOOLS_API TerrainHeightChanges final {
public:
    // 바뀐 값의 종류다. 종류마다 따로 견준다.
    enum class Part : uint8 {
        Heights,
        Holes,
    };

    TerrainHeightChanges() noexcept = default;
    TerrainHeightChanges(TerrainHeightChanges&&) noexcept = default;
    TerrainHeightChanges& operator=(TerrainHeightChanges&&) noexcept = default;
    TerrainHeightChanges(const TerrainHeightChanges&) = delete;
    TerrainHeightChanges& operator=(const TerrainHeightChanges&) = delete;

    // 칸 componentKey의 part가 area에서 바뀌었다. before와 after는 그 component의 part 전체의
    // 바뀌기 전과 뒤의 해시다. 같은 component는 사각형을 합친다. 할당 실패는 OutOfMemory다(앞서
    // 모은 것은 그대로다).
    Result<void> Add(const Guid& terrainGuid, IntVec2 componentKey, Part part,
                     const TerrainHeightsArea& area, const ContentHash& before,
                     const ContentHash& after) noexcept;

    // 칸 전체가 바뀌었다(칸이 생겼거나 없어졌다). 값을 견주지 않는다. 오류는 Add와 같다.
    Result<void> AddComponent(const Guid& terrainGuid, IntVec2 componentKey,
                              int32 componentSizeQuads) noexcept;

    bool IsEmpty() const noexcept {
        return terrains_.IsEmpty();
    }

    void Clear() noexcept {
        terrains_.Clear();
    }

    usize TerrainCount() const noexcept {
        return terrains_.Size();
    }

    // index번 지형이다(처음 바뀐 순서). index는 TerrainCount() 안이어야 한다.
    const Guid& TerrainAt(usize index) const noexcept {
        return terrains_[index].guid;
    }

    // index번 지형에서 처음 값과 달라진 component의 사각형을 out 끝에 더한다. 모두 제자리로
    // 돌아왔으면 더하지 않는다. 할당 실패는 OutOfMemory다.
    Result<void> AppendAreas(usize index, Array<TerrainHeightsArea>& out) const noexcept;

private:
    static constexpr usize PartCount = 2;

    struct PartChange {
        bool isNoted = false;
        TerrainHeightsArea area;
        ContentHash original;
        ContentHash current;
    };

    struct ComponentChange {
        bool isWhole = false;
        TerrainHeightsArea whole;
        PartChange parts[PartCount];
    };

    struct TerrainChange {
        Guid guid;
        Array<ComponentChange> components{TerrainAllocator()};
        // 칸 키 → components 번호다.
        HashMap<uint64, usize> indices{TerrainAllocator()};
    };

    // 지형과 칸의 자리를 찾거나 만든다. 포인터는 다음 호출까지 유효하다.
    Result<ComponentChange*> FindOrAdd(const Guid& terrainGuid, IntVec2 componentKey) noexcept;

    Array<TerrainChange> terrains_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
