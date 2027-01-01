#include "LevelStreamingCook.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/StreamingCellRecord.generated.h>
#include <LevelAssets/WorldLayerAsset.generated.h>
#include <LevelAssets/WorldLayerAsset.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>

namespace rocks::level_detail {

namespace level_streaming_cook {

constexpr LogCategory LogLevelStreamingCook{"LevelAssets"};

} // namespace level_streaming_cook

Result<WorldLayerType> LevelStreamingCookHost::ReadLayerType(AssetId layer) noexcept {
    using Out = Result<WorldLayerType>;
    if (auto indexed = context_.index->FindById(layer); !indexed) {
        if (indexed.Error() != ErrorCode::NotFound) {
            return FailLayer(AssetDiagnosticCode::None, indexed.Error(), layer);
        }

        // 지운 층은 켤 수 없으므로 없는 층으로 다룬다(UE도 에셋 없는 data layer를 무시한다).
        Log::Warning(level_streaming_cook::LogLevelStreamingCook,
                     "Level {Level} world layer {Layer} has no asset; its actors are cooked "
                     "without the layer",
                     context_.entry->id.value, layer.value);
        return Out::Success(WorldLayerType::Editor);
    }

    // 층 에셋은 편집기 패키지 Registry에 있다.
    ObjectAccessScope scope(context_.access);
    ObjectRegistry& registry = *context_.registry;
    AssetDiagnostic opened;
    auto package = context_.dependencies->Open(layer, &opened);
    if (!package) {
        return FailLayer(opened.code, package.Error(), layer);
    }

    auto asset = registry.FindChild(context_.access, package.Value(), StringView());
    if (!asset) {
        return FailLayer(AssetDiagnosticCode::MissingDependency, asset.Error(), layer);
    }

    auto borrowed = registry.Resolve<WorldLayerAsset>(context_.access, asset.Value());
    if (!borrowed) {
        return FailLayer(AssetDiagnosticCode::TypeMismatch, borrowed.Error(), layer);
    }

    auto value = borrowed.Value().Get();
    return value ? Out::Success(value.Value()->layerType)
                 : FailLayer(AssetDiagnosticCode::None, value.Error(), layer);
}

Result<WorldLayerType> LevelStreamingCookHost::FailLayer(AssetDiagnosticCode code, ErrorCode error,
                                                         AssetId layer) noexcept {
    Log::Error(level_streaming_cook::LogLevelStreamingCook,
               "Level {Level} world layer {Layer} could not be opened: {Error}",
               context_.entry->id.value, layer.value, ErrorCodeName(error));
    (void)Fail(code, error, layer);
    return Result<WorldLayerType>::Failure(error);
}

Result<void> LevelStreamingCookHost::Fail(AssetDiagnosticCode code, ErrorCode error,
                                          AssetId related) noexcept {
    return LevelCookFail(context_, code, error, related);
}

Result<void> LevelStreamingCookHost::Warn(AssetDiagnosticCode code, AssetId related) noexcept {
    return PushLevelCookWarning(context_, code, related, ErrorCode::None);
}

Result<void> MakeStreamingCellRecords(LevelStreamingCookState& state, Array<LevelRecodePart>& parts,
                                      LevelCookReferenceReader& reader, bool packBulk,
                                      CookChainedBulkSource& bulk,
                                      Array<StreamingCellRecord>& out) noexcept {
    CookContext& context = *state.context;
    Allocator& allocator = *context.allocator;
    out.Clear();
    if (!out.TryReserve(parts.Size()) || !state.packed.TryReserve(parts.Size())) {
        return LevelCookFail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
    }

    usize largest = 0;
    LevelCookReferences references(allocator);
    for (usize index = 0; index < parts.Size(); ++index) {
        LevelRecodePart& part = parts[index];
        StreamingCellRecord record(allocator);
        if (auto described = DescribeStreamingCell(state, index, record); !described) {
            return LevelCookFail(context, AssetDiagnosticCode::None, described.Error());
        }

        if (auto merged = MergeWorldBodySoftUses(part.placementSoft.View(), part.body.softUses);
            !merged) {
            return LevelCookFail(context, AssetDiagnosticCode::None, merged.Error());
        }

        if (auto added = AppendCookedBodyTypes(context, part.placementTypes.View(), part.body);
            !added) {
            return added;
        }

        if (auto added =
                reader.AddScriptAssets(state.scripts, part.placementTypes.View(), part.body);
            !added) {
            return added;
        }

        if (auto read = reader.Read(part.body.softUses.View(), references); !read) {
            return read;
        }

        (void)state.packed.TryPushBack(Array<uint8>(allocator));
        auto body = PlaceLevelCookBody(part.body.bytes.View(), packBulk, state.packed[index], bulk);
        if (!body) {
            return LevelCookFail(context, AssetDiagnosticCode::None, body.Error());
        }

        record.body = body.Value().data;
        record.bodyCodec = body.Value().codec;
        record.bodyRawBytes = body.Value().rawBytes;
        record.bodyTypes = Move(part.body.description.types);
        record.bodySubobjects = Move(part.body.description.subobjects);
        record.objectCount = part.body.description.objectCount;
        record.actorCount = part.body.actorCount;
        record.assets = Move(references.assets);
        record.softReferences = Move(references.soft);
        if (part.body.bytes.Size() > parts[largest].body.bytes.Size()) {
            largest = index;
        }

        Log::Debug(level_streaming_cook::LogLevelStreamingCook,
                   "Level {Level} cell {Cell}: {Actors} actors, {Bytes} body bytes, {Assets} "
                   "assets",
                   context.entry->id.value, record.name.View(), record.actorCount,
                   part.body.bytes.Size(), record.assets.Size());
        (void)out.TryPushBack(Move(record));
    }

    if (!out.IsEmpty()) {
        Log::Info(level_streaming_cook::LogLevelStreamingCook,
                  "Level {Level} was split into {Cells} streaming cells; {Rows} rows stay in the "
                  "main body; the largest cell is {Cell} with {Actors} actors and {Bytes} body "
                  "bytes",
                  context.entry->id.value, out.Size(), state.partition.persistentRows.Size(),
                  out[largest].name.View(), out[largest].actorCount,
                  parts[largest].body.bytes.Size());
    }

    return Result<void>::Success();
}

Result<void> MoveComponentRowsToCells(LevelStreamingCookState& state,
                                      Array<LevelComponentData>& rows,
                                      Array<StreamingCellRecord>& cells) noexcept {
    usize kept = 0;
    for (usize index = 0; index < rows.Size(); ++index) {
        const uint32* cell = state.actorCells.Find(rows[index].entity);
        if (cell != nullptr) {
            if (auto pushed = cells[*cell].componentData.TryPushBack(Move(rows[index])); !pushed) {
                return LevelCookFail(*state.context, AssetDiagnosticCode::None, pushed.Error());
            }

            continue;
        }

        if (kept != index) {
            rows[kept] = Move(rows[index]);
        }

        ++kept;
    }

    if (kept == rows.Size()) {
        return Result<void>::Success();
    }

    if (auto removed = rows.TryRemoveAt(kept, rows.Size() - kept); !removed) {
        return LevelCookFail(*state.context, AssetDiagnosticCode::None, removed.Error());
    }

    return Result<void>::Success();
}

Result<void> WriteStreamingLayerKey(Allocator& allocator, NuggetKeyWriter& writer,
                                    const AssetIndexEntry& entry,
                                    const AssetIndex& index) noexcept {
    Array<const AssetIndexEntry*> layers(allocator);
    for (const PackageDependencyEntry& dependency : entry.dependencies) {
        auto found = index.FindById(dependency.asset);
        if (!found) {
            // 같은 id가 둘이면 키 계산이 그 에셋을 따로 진단한다.
            if (found.Error() == ErrorCode::NotFound || found.Error() == ErrorCode::AlreadyExists) {
                continue;
            }

            return Result<void>::Failure(found.Error());
        }

        if (!(found.Value()->type == GeneratedType<WorldLayerAsset>::Id())) {
            continue;
        }

        if (auto pushed = layers.TryPushBack(found.Value()); !pushed) {
            return pushed;
        }
    }

    writer.WriteList(layers.Size());
    for (const AssetIndexEntry* layer : layers) {
        writer.WriteGuid(layer->id.value);
        writer.WriteDigest(layer->fingerprint.digest);
    }

    return Result<void>::Success();
}

} // namespace rocks::level_detail
