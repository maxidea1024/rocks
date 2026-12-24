// 머티리얼의 grass 이름 테이블(Docs/Design/Terrain 6.8.4절).
#include <Core/Algorithms.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Terrain/Grass/TerrainGrassMap.h>
#include <Terrain/Grass/TerrainGrassTypeTable.h>
#include <Terrain/Grass/TerrainNamedGrassType.h>

namespace rocks {

Result<SharedPtr<const TerrainGrassTypeTable>>
TerrainGrassTypeTable::TryCreate(Array<TerrainGrassTypeBinding>&& bindings) noexcept {
    using Created = Result<SharedPtr<const TerrainGrassTypeTable>>;
    for (const TerrainGrassTypeBinding& binding : bindings) {
        if (binding.grass.IsNone()) {
            return Created::Failure(ErrorCode::InvalidArgument);
        }
    }

    algo::Sort(bindings.View(), [](const TerrainGrassTypeBinding& left,
                                   const TerrainGrassTypeBinding& right) noexcept {
        return TerrainGrassKeyLess(left.grass, right.grass);
    });
    for (usize index = 1; index < bindings.Size(); ++index) {
        if (bindings[index - 1].grass == bindings[index].grass) {
            return Created::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto made = SharedPtr<TerrainGrassTypeTable>::TryMake(TerrainAllocator());
    if (!made) {
        return Created::Failure(made.Error());
    }

    made.Value()->bindings_ = Move(bindings);
    return Created::Success(SharedPtr<const TerrainGrassTypeTable>(Move(made.Value())));
}

Result<SharedPtr<const TerrainGrassTypeTable>>
TerrainGrassTypeTable::FromNames(Span<const TerrainNamedGrassType> types,
                                 NamePool& names) noexcept {
    using Created = Result<SharedPtr<const TerrainGrassTypeTable>>;
    if (types.IsEmpty()) {
        return Created::Success(SharedPtr<const TerrainGrassTypeTable>{});
    }

    Array<TerrainGrassTypeBinding> bindings(TerrainAllocator());
    for (const TerrainNamedGrassType& type : types) {
        auto name = names.Acquire(type.name);
        if (!name) {
            return Created::Failure(name.Error());
        }

        if (auto added = bindings.TryPushBack(
                TerrainGrassTypeBinding{name.Value().Key(), type.grassType.asset});
            !added) {
            return Created::Failure(added.Error());
        }
    }

    return TryCreate(Move(bindings));
}

} // namespace rocks
