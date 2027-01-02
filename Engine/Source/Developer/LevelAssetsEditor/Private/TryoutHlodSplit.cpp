#include "TryoutHlodSplit.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>

namespace rocks::level_detail {

namespace tryout_hlod_split {

constexpr LogCategory LogTryoutHlod{"LevelAssets"};

// 레벨 에셋이 가리키는 굽기 결과다. 저장한 적 없는 레벨이면 빈 id다.
Result<AssetId> PointedData(EditorPackageSet& packages, AssetId level) noexcept {
    using Out = Result<AssetId>;
    const EditorPackageInfo* info = packages.Find(level);
    if (info == nullptr) {
        return Out::Success(AssetId{});
    }

    const ObjectAccessContext access = packages.Access();
    ObjectAccessScope scope(access);
    ObjectRegistry& registry = packages.Registry();
    auto representative = registry.FindChild(access, info->package, StringView());
    if (!representative) {
        return Out::Failure(representative.Error());
    }

    auto borrowed = registry.Resolve<LevelAsset>(access, representative.Value());
    if (!borrowed) {
        return Out::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? Out::Success(value.Value()->hlodData.asset) : Out::Failure(value.Error());
}

Result<void> AddName(NamePool& names, Name name, Array<String>& out) noexcept {
    auto lease = names.Acquire(name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    String text(out.GetAllocator());
    if (auto copied = text.TryAssign(lease.Value().View()); !copied) {
        return copied;
    }

    return out.TryPushBack(Move(text));
}

// 읽은 상태의 값을 out으로 옮긴다.
Result<void> TakeState(NamePool& names, LevelHlodCookState& state, TryoutLevelHlod& out) noexcept {
    for (const HlodGridRecord& grid : state.grids) {
        if (auto added = AddName(names, grid.grid.name, out.gridNames); !added) {
            return added;
        }

        if (auto added = AddName(names, grid.sourceGrid, out.gridNames); !added) {
            return added;
        }
    }

    out.looked = state.looked;
    out.baked = state.baked;
    out.data = state.data;
    out.grids = Move(state.gridRows);
    out.cells = Move(state.cellRows);
    out.actors = Move(state.actorRows);
    if (state.source != nullptr) {
        out.level = state.source->context.entry->id;
        out.body = Move(state.source->body);
        out.types = Move(state.source->types);
        out.subobjects = Move(state.source->subobjects);
    }

    return Result<void>::Success();
}

Result<void> Read(Allocator& allocator, EditorPackageSet& packages, const AssetTypeHookTable& hooks,
                  AssetId asset, TryoutLevelHlod& out) noexcept {
    NamePool* const names = packages.Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto data = PointedData(packages, asset);
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    AssetIndexEntry entry(allocator);
    entry.id = asset;
    uint64 opens = 0;
    EditorDependencyOpener opener(packages, opens);
    AssetDiagnostic failure;
    CookContext context;
    context.allocator = &allocator;
    context.registry = &packages.Registry();
    context.access = packages.Access();
    context.entry = &entry;
    context.index = packages.Index();
    context.hooks = &hooks;
    context.dependencies = &opener;
    context.failure = &failure;

    LevelStreamingCookState streaming(allocator, context);
    LevelComponentCookState components(allocator, context, {});
    Array<LevelEntityLevel> entities(allocator);
    LevelEmbedCookState embedding(allocator, context, streaming, components, entities);
    LevelHlodCookState state(allocator, embedding);
    auto read = ReadLevelHlod(state, data.Value());
    return read ? TakeState(*names, state, out) : Move(read);
}

} // namespace tryout_hlod_split

Result<void> ReadTryoutHlod(Allocator& allocator, EditorPackageSet& packages,
                            const AssetTypeHookTable& hooks, AssetId asset,
                            TryoutLevelHlod& out) noexcept {
    out.Clear();
    auto read = tryout_hlod_split::Read(allocator, packages, hooks, asset, out);
    if (read) {
        return read;
    }

    out.Clear();
    if (read.Error() == ErrorCode::OutOfMemory) {
        return read;
    }

    Log::Warning(tryout_hlod_split::LogTryoutHlod,
                 "HLOD of level {Level} could not be read ({Error}); the level is played without "
                 "it",
                 asset.value, ErrorCodeName(read.Error()));
    return Result<void>::Success();
}

TryoutHlodSplit::TryoutHlodSplit(Allocator& allocator, AssetId asset, const TryoutLevelHlod& hlod,
                                 LevelStreamingSplitState& streaming) noexcept
    : source(hlod), outerEntry(allocator), levelEntry(allocator), grids(allocator),
      split(outer, streaming) {
    outerEntry.id = asset;
    levelEntry.id = hlod.level;
    outer.allocator = &allocator;
    outer.entry = &outerEntry;
    outer.failure = &failure;
    level = outer;
    level.entry = &levelEntry;
}

Result<void> TryoutHlodSplit::Open(NamePool& names) noexcept {
    for (usize index = 0; index < source.grids.Size(); ++index) {
        auto name = names.TryIntern(source.gridNames[index * 2].View());
        auto sourceName = names.TryIntern(source.gridNames[index * 2 + 1].View());
        if (!name || !sourceName) {
            return Result<void>::Failure(name ? sourceName.Error() : name.Error());
        }

        HlodGridRecord record = source.grids[index];
        record.grid.name = name.Value();
        record.sourceGrid = sourceName.Value();
        if (auto pushed = grids.TryPushBack(record); !pushed) {
            return pushed;
        }
    }

    split.looked = source.looked;
    split.baked = source.baked;
    split.data = source.data;
    split.grids = grids.View();
    split.cells = source.cells.View();
    split.actors = source.actors.View();
    if (!source.body.IsEmpty()) {
        split.levelContext = &level;
        split.body = source.body.View();
        split.tables = WorldBodyTables{source.types.View(), source.subobjects.View()};
    }

    return Result<void>::Success();
}

} // namespace rocks::level_detail
