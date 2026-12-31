#pragma once

#include <Base/Types.h>
#include <Core/Hash/TypeHash.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 칸의 표 하나에서 줄을 가리킨다. 표가 묶음인지 바닥인지는 쓰는 쪽이 안다.
struct FoliageRowKey {
    // FoliageCellComponent다.
    ObjectHandle cell;
    uint32 row = 0;

    bool operator==(const FoliageRowKey&) const noexcept = default;
};

template <>
struct Hash<FoliageRowKey> {
    uint64 operator()(const FoliageRowKey& key) const noexcept {
        return HashCombine(Hash<ObjectHandle>{}(key.cell), key.row);
    }
};

} // namespace rocks
