#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

#include "TerrainGrassHoldItem.h"

namespace rocks {

// World 하나에서 쥐고 있는 자리들이다. TerrainGrassSystem이 갖고, 핸들은 약하게 가리킨다.
class TerrainGrassHoldList {
public:
    // 자리를 더하고 그 번호를 돌려준다. 번호는 다시 쓰지 않는다. 오류: 할당 실패.
    Result<uint64> Add(const Vec3d& location, TerrainGrassHoldState state) noexcept;

    void Remove(uint64 id) noexcept;

    const TerrainGrassHoldItem* Find(uint64 id) const noexcept;

    bool IsEmpty() const noexcept {
        return items_.IsEmpty();
    }

    Span<TerrainGrassHoldItem> Items() noexcept {
        return items_.View();
    }

    // 아직 끝나지 않은 자리가 있는지다.
    bool HasLoading() const noexcept;

    // 렌더 연결이 없다. 모두 NoRenderer로 한다.
    void StopRendering() noexcept;

private:
    Array<TerrainGrassHoldItem> items_{TerrainAllocator()};
    uint64 lastId_ = 0;
};

} // namespace rocks
