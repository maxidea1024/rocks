#include "LevelLoaderComponentData.h"

#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelEntityLookup.h>
#include <Object/CookedLevelData.h>
#include <Object/ObjectAccessContext.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

// 레벨 로드의 쿠킹 componentData 적용이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.6절).
namespace rocks::level_detail {

namespace {

constexpr LogCategory LogLevelLoaderComponentData{"LevelAssets"};

StringView LoadedTypeName(const TypeLease& lease) noexcept {
    const Span<const char> name = lease.Schema().name;
    return StringView(name.Data(), name.Size());
}

// LP9로 건너뛴 객체의 행을 버리는 Warning이다.
void DropSkippedRow(AssetId asset, const LevelComponentData& row, StringView reason) noexcept {
    Log::Warning(LogLevelLoaderComponentData,
                 "Level {Level} cooked component data at entity {High}:{Low} path '{Path}' (type "
                 "{Type}) {Reason} while the level skipped objects of unknown types; it is dropped",
                 asset.value, row.entity.high, row.entity.low, row.subPath.View(), row.type,
                 reason);
}

Result<void> CorruptRow(AssetId asset, usize index, const LevelComponentData& row,
                        StringView reason) noexcept {
    Log::Error(LogLevelLoaderComponentData,
               "Level {Level} cooked component data at entity {High}:{Low} path '{Path}' (row "
               "{Row}, type {Type}) {Reason}; the level is not loaded",
               asset.value, row.entity.high, row.entity.low, row.subPath.View(), index, row.type,
               reason);
    return Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace

Result<void> ApplyLoadedLevelComponentData(Allocator& allocator, World& world, ObjectHandle level,
                                           AssetId asset, Span<const LevelComponentData> rows,
                                           Span<const Span<const uint8>> bytes, uint32 skippedNodes,
                                           uint32& skippedRows) noexcept {
    skippedRows = 0;
    if (rows.IsEmpty()) {
        return Result<void>::Success();
    }

    if (bytes.Size() != rows.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    ObjectAccessScope scope(access);
    Array<LevelEntityActor> table(allocator);
    if (auto built = BuildLevelEntityTable(registry, access, level, table); !built) {
        if (built.Error() != ErrorCode::OutOfMemory) {
            Log::Error(LogLevelLoaderComponentData,
                       "Level {Level} actors could not be listed to apply cooked component data: "
                       "{Error}",
                       asset.value, ErrorCodeName(built.Error()));
        }

        return built;
    }

    TypeRegistry& types = registry.Types();
    for (usize index = 0; index < rows.Size(); ++index) {
        const LevelComponentData& row = rows[index];
        // LP9: 건너뛴 노드가 있으면 모르는 형의 행은 버린다(형 조회의 다른 오류는 손상이다).
        if (skippedNodes != 0) {
            auto registered = types.Acquire(row.type);
            if (!registered && registered.Error() != ErrorCode::NotFound) {
                return CorruptRow(asset, index, row, "could not look up its saved type");
            }

            if (!registered) {
                DropSkippedRow(asset, row, "is of a type that is not registered");
                ++skippedRows;
                continue;
            }
        }

        EntityRef key(allocator);
        key.entity = row.entity;
        if (auto assigned = key.subPath.TryAssign(row.subPath.View()); !assigned) {
            return assigned;
        }

        // 건너뛴 노드가 있으면 노드를 못 찾는 행도 버린다(소유 Actor나 경로 중간 객체가 모르는
        // 형으로 빠졌을 수 있다 — 런타임은 읽기 전용으로 열 수 없으므로 레벨을 막지 않는다).
        const ObjectHandle node = FindLevelEntityNode(registry, access, table.View(), key);
        if (node.IsNull()) {
            if (skippedNodes != 0) {
                DropSkippedRow(asset, row, "has no object (an object on its path was skipped)");
                ++skippedRows;
                continue;
            }

            return CorruptRow(asset, index, row, "has no object in the level");
        }

        auto lease = registry.AcquireType(access, node);
        if (!lease) {
            return CorruptRow(asset, index, row, "could not look up the type of its object");
        }

        if (lease.Value().Schema().id != row.type) {
            Log::Error(LogLevelLoaderComponentData,
                       "Level {Level} cooked component data (row {Row}) was cooked for type {Type} "
                       "but the object is {Object}",
                       asset.value, index, row.type, LoadedTypeName(lease.Value()));
            return CorruptRow(asset, index, row, "does not match the type of its object");
        }

        auto read = ReadNodeCookedLevelData(registry, access, node, bytes[index]);
        if (!read) {
            if (read.Error() == ErrorCode::NotFound) {
                return CorruptRow(asset, index, row, "has no ReadCookedLevelData hook to read it");
            }

            return read;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::level_detail
