#pragma once

#include "FoliageFollowHooks.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageType.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Placement/FoliagePaintTypeSource.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class World;

// 땅에 다시 붙일 식생의 기울기 규칙을 읽는다(Docs/Design/Foliage 12.6절). 명령 하나 동안 쓴다.
class FoliageFollowTypes final : public FoliagePaintTypeSource {
public:
    using OpenType = Delegate<Result<FoliageOpenType>(const AssetId&)>;

    // 둘을 빌린다. open은 비어 있어도 된다.
    FoliageFollowTypes(World& world, const OpenType& open) noexcept : world_(world), open_(open) {
    }

    // 읽지 못하면 Warning을 한 번 남긴다.
    const FoliagePaintType* Find(const SoftObjectRef<FoliageType>& type) noexcept override;

private:
    struct Entry {
        AssetId type;
        // 읽지 못했으면 비어 있다.
        UniquePtr<FoliagePaintType> paint;
    };

    Result<FoliagePaintType> Read(const SoftObjectRef<FoliageType>& type) const noexcept;

    World& world_;
    const OpenType& open_;
    Array<Entry> entries_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
