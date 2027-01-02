#include "TryoutLevelEmbed.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetCooker/CookProcessor.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetIndex.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelEntityLookup.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/NativeEditData.h>
#include <Object/TypeLease.h>
#include <World/EntityRef.h>

#include "LevelComponentCook.h"
#include "LevelEmbedCook.h"
#include "LevelRecode.h"
#include "LevelStreamingCook.h"
#include "TryoutLevelPrepare.h"

// Tryout 레벨의 안쪽 레벨 굽기다(Docs/Design/WorldStreaming 3.8절 11).
namespace rocks::level_detail {

namespace tryout_level_embed {

constexpr LogCategory LogTryoutLevelEmbed{"LevelAssets"};

// 합치는 임시 Registry의 문맥 값이다("LEVLTRYB").
constexpr ContextId TryoutEmbedRegistryContext{0x4c45564c54525942ull, 1};

// 합친 본문의 native 노드를 고르는 상태다(LevelRecodeComponentData::cook의 user).
struct NativeRun {
    NativeRun(Allocator& runAllocator, const TryoutLevelBody& tryoutBody,
              const LevelComponentCookState& componentState) noexcept
        : allocator(runAllocator), body(tryoutBody), components(componentState), kept(runAllocator),
          nodes(runAllocator), blocks(runAllocator) {
    }

    Allocator& allocator;
    const TryoutLevelBody& body;
    // 안쪽 레벨의 componentData 행과 그 노드다.
    const LevelComponentCookState& components;
    // 합친 뒤에도 있는 body.nativeNodes 번호다.
    Array<uint32> kept;
    // 안쪽 레벨에서 더하는 노드와 그 Tryout 용도 블록이다(같은 순서).
    Array<EntityRef> nodes;
    Array<Array<uint8>> blocks;
};

// 바깥 레벨의 native 노드 가운데 인스턴스 Actor와 함께 빠진 것을 뺀다.
Result<void> KeepOuterNodes(NativeRun& run, ObjectRegistry& registry,
                            const ObjectAccessContext& access, ObjectHandle level) noexcept {
    if (run.body.nativeNodes.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<LevelEntityActor> table(run.allocator);
    if (auto built = BuildLevelEntityTable(registry, access, level, table); !built) {
        return built;
    }

    for (usize index = 0; index < run.body.nativeNodes.Size(); ++index) {
        if (FindLevelEntityNode(registry, access, table.View(), run.body.nativeNodes[index])
                .IsNull()) {
            continue;
        }

        if (auto pushed = run.kept.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 행 하나를 노드에 읽고 Tryout 용도 블록으로 다시 쓴다. 오류: 형 조회 오류, 노드 형이 행과 다름
// TypeMismatch, hook 오류, 할당 실패.
Result<void> ConvertRow(ObjectRegistry& registry, const ObjectAccessContext& access,
                        const LevelComponentCookRow& row, ObjectHandle node,
                        Array<uint8>& block) noexcept {
    auto type = registry.AcquireType(access, node);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!(type.Value().Id() == row.type)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (auto read = ReadNodeNativeEditData(registry, access, node, NativeEditDataPurpose::LevelSave,
                                           row.bytes);
        !read) {
        return read;
    }

    return AppendNativeEditData(registry, access, Span<const ObjectHandle>(&node, 1), block,
                                NativeEditDataPurpose::Tryout);
}

// 안쪽 레벨의 componentData 행을 native 블록으로 바꾼다. Cooked 본문에 실리지 않는 노드의 행은
// Tryout World에 둘 곳이 없어 버린다(EncodeLevelForTryout과 같다).
Result<void> TakeEmbeddedRows(NativeRun& run, ObjectRegistry& registry,
                              const ObjectAccessContext& access, ObjectHandle level) noexcept {
    const LevelComponentCookState& components = run.components;
    if (components.rows.IsEmpty()) {
        return Result<void>::Success();
    }

    LevelBodyEncodeResult cooked(run.allocator);
    if (auto encoded = EncodeLevelBody(run.allocator, registry, registry.Types(), access, level,
                                       LevelSaveConfig::Cooked, cooked);
        !encoded) {
        return encoded;
    }

    algo::Sort(cooked.nodes.View(), &ObjectHandleLess);
    for (usize index = 0; index < components.rows.Size(); ++index) {
        const ObjectHandle node = components.nodes[index];
        const usize at = algo::LowerBound(cooked.nodes.View(), node, &ObjectHandleLess);
        if (at >= cooked.nodes.Size() || cooked.nodes[at] != node) {
            continue;
        }

        const LevelComponentCookRow& row = components.rows[index];
        // 블록과 노드는 body가 이어받는다.
        Array<uint8> block(run.body.nativeData.GetAllocator());
        if (auto converted = ConvertRow(registry, access, row, node, block); !converted) {
            if (converted.Error() == ErrorCode::OutOfMemory) {
                return converted;
            }

            const LevelComponentRowOwner& owner = components.owners[index];
            Log::Error(LogTryoutLevelEmbed,
                       "Level {Inner} component data row {Row} (path '{Path}') could not be read "
                       "to embed it in level {Level} for tryout: {Error}",
                       owner.context->entry->id.value, owner.rowIndex, row.subPath,
                       run.body.level.value, ErrorCodeName(converted.Error()));
            continue;
        }

        EntityRef ref(run.body.nativeNodes.GetAllocator());
        ref.entity = row.entity;
        if (!ref.subPath.TryAssign(row.subPath) || !run.nodes.TryPushBack(Move(ref)) ||
            !run.blocks.TryPushBack(Move(block))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// 합친 본문을 인코딩한 뒤에 부른다(LevelRecodeComponentData::cook).
Result<void> TakeNativeNodes(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle level, Span<const ObjectHandle>, void* user) noexcept {
    NativeRun& run = *static_cast<NativeRun*>(user);
    auto taken = KeepOuterNodes(run, registry, access, level);
    if (taken) {
        taken = TakeEmbeddedRows(run, registry, access, level);
    }

    if (!taken) {
        Log::Error(LogTryoutLevelEmbed,
                   "Level {Level} native edit data could not be copied with its embedded levels: "
                   "{Error}",
                   run.body.level.value, ErrorCodeName(taken.Error()));
    }

    return taken;
}

// 남은 바깥 노드 뒤에 안쪽 노드를 이어 body의 native 데이터를 바꾼다. 실패하면 body는 그대로다.
Result<void> ReplaceNativeNodes(NativeRun& run, TryoutLevelBody& body) noexcept {
    const usize count = run.kept.Size() + run.nodes.Size();
    Array<EntityRef> nodes(body.nativeNodes.GetAllocator());
    Array<Array<uint8>> blocks(body.nativeData.GetAllocator());
    if (!nodes.TryReserve(count) || !blocks.TryReserve(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const uint32 index : run.kept) {
        (void)nodes.TryPushBack(Move(body.nativeNodes[index]));
        (void)blocks.TryPushBack(Move(body.nativeData[index]));
    }

    for (usize index = 0; index < run.nodes.Size(); ++index) {
        (void)nodes.TryPushBack(Move(run.nodes[index]));
        (void)blocks.TryPushBack(Move(run.blocks[index]));
    }

    body.nativeNodes = Move(nodes);
    body.nativeData = Move(blocks);
    return Result<void>::Success();
}

// 합친 본문의 타입과 그 값이 고른 클래스를 types에 더한다(TypeId 순·중복 없음).
Result<void> AddBodyClassTypes(const LevelBodyEncodeResult& body, Array<TypeId>& types) noexcept {
    for (const WorldBodyType& row : body.description.types) {
        if (auto pushed = types.TryPushBack(row.type); !pushed) {
            return pushed;
        }
    }

    if (auto added = types.TryAppend(body.classUses.View()); !added) {
        return added;
    }

    SortLevelTypes(types);
    return Result<void>::Success();
}

} // namespace tryout_level_embed

Result<void> EmbedTryoutLevels(Allocator& allocator, World& edit, EditorPackageSet& packages,
                               const AssetTypeHookTable& hooks,
                               Span<const LevelInstanceRow> instances,
                               Span<const LevelInstanceRow> standalone,
                               TryoutLevelBody& body) noexcept {
    if (instances.IsEmpty() && standalone.IsEmpty()) {
        return Result<void>::Success();
    }

    // 합치기는 쿠킹 문맥으로 레벨을 연다. 바깥 레벨은 저장한 적이 없을 수 있어 id만 준다.
    AssetIndexEntry entry(allocator);
    entry.id = body.level;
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

    LevelInstanceBounds bounds(allocator, context);
    if (auto widened = bounds.Widen(body.level, standalone, body.streaming.descriptors.View());
        !widened) {
        return widened;
    }

    if (instances.IsEmpty()) {
        return Result<void>::Success();
    }

    LevelStreamingCookState streaming(allocator, context);
    streaming.enabled = true;
    streaming.descriptors = Move(body.streaming.descriptors);
    LevelComponentCookState components(allocator, context, {});
    // 데이터가 상한 행 때문에 레벨 전체를 돌려 보지 못하게 하지 않는다.
    components.skipsBadRows = true;
    Array<LevelEntityLevel> entities(allocator);
    LevelEmbedCookState embedding(allocator, context, streaming, components, entities);
    embedding.cookComponents = true;
    embedding.cookPlacements = false;
    embedding.bounds = &bounds;
    if (auto copied = embedding.embedded.TryAppend(instances); !copied) {
        return copied;
    }

    if (auto copied = embedding.standalone.TryAppend(standalone); !copied) {
        return copied;
    }

    LevelRecodeCells cells;
    cells.config = LevelSaveConfig::Editor;
    cells.embed = &EmbedLevelInstances;
    cells.embedUser = &embedding;
    tryout_level_embed::NativeRun native(allocator, body, components);
    LevelRecodeComponentData componentData;
    componentData.cook = &tryout_level_embed::TakeNativeNodes;
    componentData.user = &native;
    // 안쪽 레벨의 배치와 객체가 쓰는 클래스도 상주시켜야 한다. 바깥 배치의 것까지 다시 모은다.
    Array<TypeId> classTypes(allocator);
    Array<AssetId> placedSources(allocator);
    LevelRecodePlacements placements;
    placements.hooks = &hooks;
    placements.classTypes = &classTypes;
    placements.sources = &placedSources;
    LevelBodyEncodeResult embedded(allocator);
    LevelRecodeReport report;
    auto recoded =
        RecodeLevelBodyCooked(allocator, edit.Objects(), body.level, body.bytes.View(),
                              WorldBodyTables{body.types.View(), body.subobjects.View()},
                              tryout_level_embed::TryoutEmbedRegistryContext, TryoutLevelCopyUse,
                              embedded, report, &placements, nullptr, &componentData, &cells);
    if (recoded) {
        recoded = tryout_level_embed::ReplaceNativeNodes(native, body);
    }

    if (recoded) {
        recoded = tryout_level_embed::AddBodyClassTypes(embedded, classTypes);
    }

    if (!recoded) {
        const AssetDiagnosticCode code =
            report.code != AssetDiagnosticCode::None ? report.code : failure.code;
        Log::Error(tryout_level_embed::LogTryoutLevelEmbed,
                   "Level {Level} level instances could not be embedded for tryout: {Error} "
                   "(diagnostic {Code})",
                   body.level.value, ErrorCodeName(recoded.Error()), AssetDiagnosticName(code));
        return recoded;
    }

    body.bytes = Move(embedded.bytes);
    body.types = Move(embedded.description.types);
    body.subobjects = Move(embedded.description.subobjects);
    body.actorCount = embedded.actorCount;
    body.classTypes = Move(classTypes);
    body.placedSources = Move(placedSources);
    body.streaming.descriptors = Move(streaming.descriptors);
    body.streaming.embeddedInstances = Move(streaming.embeddedInstances);
    return Result<void>::Success();
}

} // namespace rocks::level_detail

#endif
