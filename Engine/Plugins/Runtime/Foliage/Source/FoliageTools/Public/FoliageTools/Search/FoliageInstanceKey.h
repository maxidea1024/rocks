#pragma once

#include <Base/Types.h>
#include <Core/Hash/TypeHash.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 편집하는 World에서 식생 하나를 가리킨다. 식생을 지웠다 되살려도 같다.
struct FoliageInstanceKey {
    // FoliageCellComponent다.
    ObjectHandle cell;
    // 칸의 타입 표(FoliageCellComponent::Types)의 번호다.
    uint32 block = 0;
    // 식생 번호(FoliageInstance::id)다.
    uint32 id = 0;

    bool operator==(const FoliageInstanceKey&) const noexcept = default;
};

template <>
struct Hash<FoliageInstanceKey> {
    uint64 operator()(const FoliageInstanceKey& key) const noexcept {
        return HashCombine(Hash<ObjectHandle>{}(key.cell),
                           (static_cast<uint64>(key.block) << 32) | key.id);
    }
};

} // namespace rocks
