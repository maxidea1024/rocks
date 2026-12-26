// 저장된 레벨에서 Polyte 묶음의 재료 읽기(Docs/Design/Terrain 16.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainPolyteRows.h"

#include <AssetRuntime/PackageWriter.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelComponentData.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <Terrain/Polyte/TerrainPolyteGroups.h>
#include <Terrain/Polyte/TerrainPolyteRecipe.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <WorldBody/WorldBody.h>

namespace rocks {

static_assert(TerrainEditDataFormat::HeaderBytes <= LevelComponentData::MaxHeadBytes,
              "the owner of terrain edit data must be readable from a level row");

Result<TerrainComponentEditData>
TerrainPolyteRows::ReadData(PackageBulkSource& bulk, const LevelComponentData& row) noexcept {
    auto stored = bulk.ReadBulk(row.data);
    auto bytes = stored ? DecodeWorldBodyBytes(row.codec, row.rawBytes, MaxLevelBodyBytes,
                                               stored.Value(), scratch_)
                        : Result<Span<const uint8>>::Failure(stored.Error());
    return bytes ? TerrainEditDataFormat::TryRead(bytes.Value())
                 : Result<TerrainComponentEditData>::Failure(bytes.Error());
}

Result<void> TerrainPolyteRows::FindOwned(Span<const LevelComponentData> rows, const Guid& terrain,
                                          Array<Owned>& owned, ErrorCode& otherwise) noexcept {
    otherwise = ErrorCode::CorruptData;
    const TypeId type = GeneratedType<TerrainComponent>::Id();
    for (const LevelComponentData& row : rows) {
        // 저장 hook은 편집 데이터가 없는 component에 0 byte를 쓴다.
        if (row.type != type || row.data.IsEmpty()) {
            continue;
        }

        // 앞 byte의 사본이 없으면 그것을 두기 전에 저장한 행이다.
        auto header = row.head.IsEmpty() ? Result<TerrainEditDataHeader>::Success({})
                                         : TerrainEditDataFormat::TryReadHeader(row.head.View());
        if (!header || header.Value().owner.terrainGuid != terrain) {
            // 다른 지형의 행일 수 있으므로 묶음을 찾지 못했을 때만 까닭으로 쓴다.
            if (!header && otherwise == ErrorCode::CorruptData) {
                otherwise = header.Error();
            } else if (header && header.Value().owner.terrainGuid == Guid{}) {
                otherwise = ErrorCode::NotReady;
            }

            continue;
        }

        if (auto pushed = owned.TryPushBack(Owned{&row, header.Value()}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainPolyteRows::Load(PackageBulkSource& bulk, Span<const LevelComponentData> rows,
                                     AssetId level, const TerrainPolyteRecipe& recipe) noexcept {
    const auto fail = [&](ErrorCode error, StringView reason) noexcept {
        Log::Error(LogTerrainTools,
                   "The Polyte mesh of the terrain component group at cell ({X}, {Y}) in level "
                   "{Level} cannot be made: {Reason} ({Error})",
                   recipe.firstCell.x, recipe.firstCell.y, level, reason, ErrorCodeName(error));
        return Result<void>::Failure(error);
    };
    Array<Owned> owned(TerrainAllocator());
    ErrorCode otherwise = ErrorCode::None;
    if (auto found = FindOwned(rows, recipe.terrainGuid, owned, otherwise); !found) {
        return found;
    }

    const auto failMissing = [&]() noexcept {
        switch (otherwise) {
        case ErrorCode::NotReady:
            return fail(otherwise, "the level was saved by an older version; open the level and "
                                   "save it again");
        case ErrorCode::Unsupported:
            return fail(otherwise, "the level was saved by a newer version");
        default:
            return fail(otherwise, "the level has no such terrain components; open the level and "
                                   "save it again");
        }
    };
    const Owned* first = nullptr;
    for (const Owned& candidate : owned) {
        first = first == nullptr && candidate.IsAt(recipe.firstCell) ? &candidate : first;
    }

    if (first == nullptr) {
        return failMissing();
    }

    // 묶음은 proxy마다 자른다. 같은 지형의 다른 region은 다른 entity다.
    const Guid proxy = first->row->entity;
    const int32 quads = first->header.componentSizeQuads;
    Array<const LevelComponentData*> members(TerrainAllocator());
    Array<IntVec2> bases(TerrainAllocator());
    for (const Owned& candidate : owned) {
        if (candidate.row->entity != proxy) {
            continue;
        }

        if (!members.TryPushBack(candidate.row) ||
            !bases.TryPushBack(candidate.header.owner.sectionBase)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    auto groups = TerrainPolyteGroups::Create(quads, bases.View());
    if (!groups) {
        return groups.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(groups.Error())
                   : fail(ErrorCode::CorruptData,
                          "the terrain components of the level overlap or are misplaced");
    }

    Span<const int32> components;
    for (usize group = 0; group < groups.Value().Count(); ++group) {
        const Span<const int32> candidate = groups.Value().Components(group);
        if (members[static_cast<usize>(candidate[0])] == first->row) {
            components = candidate;
        }
    }

    if (components.IsEmpty()) {
        return fail(ErrorCode::CorruptData,
                    "the group starts at another terrain component now; open the level and save it "
                    "again");
    }

    // sources_가 가리키므로 data_는 다 채운 뒤에 옮기지 않는다.
    if (auto reserved = data_.TryReserve(components.Size()); !reserved) {
        return reserved;
    }

    for (const int32 component : components) {
        const usize index = static_cast<usize>(component);
        auto data = ReadData(bulk, *members[index]);
        if (!data) {
            return fail(data.Error(), "the terrain data of the level cannot be read");
        }

        // 병합이 남은 채 저장된 값은 편집 소스보다 낡았다(5.4절 — component 쿠커와 같다).
        if (data.Value().merged.pending != TerrainMergeKind::None) {
            return fail(ErrorCode::NotReady,
                        "a component was saved before its terrain update finished; open the level, "
                        "wait for the terrain update and save it again");
        }

        TerrainPolyteSource source;
        source.cell = IntVec2(bases[index].x / quads, bases[index].y / quads);
        if (!data_.TryPushBack(Move(data.Value()))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        source.data = &data_[data_.Size() - 1];
        if (auto pushed = sources_.TryPushBack(source); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
