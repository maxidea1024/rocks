#include <LevelAssetsEditor/TryoutLevelCells.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/LevelStreamingCell.h>
#include <LevelAssetsEditor/LevelStreamingOwners.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldStreamingEditor/HlodSourceCells.h>
#include <WorldStreamingEditor/StreamingCellId.h>

#include "LevelRecode.h"
#include "LevelStreamingDescriptors.h"
#include "LevelStreamingSplit.h"
#include "TryoutHlodSplit.h"
#include "TryoutLevelEmbed.h"
#include "TryoutLevelNavigation.h"
#include "TryoutLevelPrepare.h"
#include "WorldLayerReading.h"

// Tryout 레벨의 셀 나누기다(Docs/Design/WorldStreaming 4.12절).
namespace rocks {

namespace tryout_level_cells {

constexpr LogCategory LogTryoutLevelCells{"LevelAssets"};

// 편집 쪽에서 미리 읽은 층 종류를 준다. 진단은 마지막 실패를 쥔다.
class TryoutSplitHost final : public level_detail::LevelStreamingSplitHost {
public:
    explicit TryoutSplitHost(const TryoutLevelStreaming& streaming) noexcept
        : streaming_(streaming) {
    }

    Result<WorldLayerType> ReadLayerType(AssetId layer) noexcept override {
        for (const TryoutLevelStreaming::Layer& entry : streaming_.layers) {
            if (entry.asset == layer) {
                return Result<WorldLayerType>::Success(entry.type);
            }
        }

        Log::Error(LogTryoutLevelCells,
                   "World layer {Layer} was not read when the level was copied for tryout",
                   layer.value);
        return Result<WorldLayerType>::Failure(ErrorCode::NotFound);
    }

    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error,
                      AssetId related) noexcept override {
        (void)related;
        code_ = code;
        return Result<void>::Failure(error);
    }

    Result<void> Warn(AssetDiagnosticCode code, AssetId related) noexcept override {
        (void)code;
        (void)related;
        return Result<void>::Success();
    }

    AssetDiagnosticCode Code() const noexcept {
        return code_;
    }

private:
    const TryoutLevelStreaming& streaming_;
    AssetDiagnosticCode code_ = AssetDiagnosticCode::None;
};

// 나눈 결과다.
struct SplitBody {
    explicit SplitBody(Allocator& allocator) noexcept
        : main(allocator), cells(allocator), mainNodes(allocator), mainNavigation(allocator) {
    }

    LevelBodyEncodeResult main;
    TryoutLevelCells cells;
    // 주 본문에 남은 native 노드 번호다.
    Array<uint32> mainNodes;
    // 주 Level의 navigation 데이터다. 비면 데이터가 없다.
    Array<uint8> mainNavigation;
    level_detail::LevelRecodeReport report;
};

// parts를 셀 표로 옮긴다.
Result<void> TakeCells(Allocator& allocator, const level_detail::LevelStreamingSplitState& state,
                       Array<level_detail::LevelRecodePart>& parts,
                       TryoutLevelCells& cells) noexcept {
    if (!cells.records.TryReserve(parts.Size()) || !cells.bodies.TryReserve(parts.Size()) ||
        !cells.nativeNodes.TryReserve(parts.Size()) || !cells.navigation.TryReserve(parts.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < parts.Size(); ++index) {
        LevelBodyEncodeResult& body = parts[index].body;
        StreamingCellRecord record(allocator);
        if (auto described = level_detail::DescribeStreamingCell(state, index, record);
            !described) {
            return described;
        }

        record.bodyRawBytes = body.bytes.Size();
        record.objectCount = body.description.objectCount;
        record.actorCount = body.actorCount;
        record.bodyTypes = Move(body.description.types);
        record.bodySubobjects = Move(body.description.subobjects);
        (void)cells.records.TryPushBack(Move(record));
        (void)cells.bodies.TryPushBack(Move(body.bytes));
        (void)cells.nativeNodes.TryPushBack(Array<uint32>(allocator));
        (void)cells.navigation.TryPushBack(Array<uint8>(allocator));
    }

    return Result<void>::Success();
}

// navigation 데이터를 쿠킹과 같게 나눈다(Docs/Design/Navigation 8.5절).
Result<void> SplitNavigation(const level_detail::LevelStreamingSplitState& state,
                             SplitBody& out) noexcept {
    const level_detail::LevelNavigationSplit& split = state.navigation;
    if (!split.IsSplit()) {
        return out.mainNavigation.TryAppend(split.Source());
    }

    auto main = split.MainData();
    if (!main) {
        return Result<void>::Failure(main.Error());
    }

    out.mainNavigation = Move(main.Value());
    for (usize index = 0; index < out.cells.records.Size(); ++index) {
        auto data = split.CellData(state.NavigationRegions(index));
        if (!data) {
            return Result<void>::Failure(data.Error());
        }

        out.cells.records[index].navigationRawBytes = data.Value().Size();
        out.cells.navigation[index] = Move(data.Value());
    }

    return Result<void>::Success();
}

// native 노드를 자기 Actor가 간 본문에 나눈다.
Result<void> SplitNativeNodes(const TryoutLevelBody& body,
                              const level_detail::LevelStreamingSplitState& state,
                              SplitBody& out) noexcept {
    for (usize index = 0; index < body.nativeNodes.Size(); ++index) {
        const uint32* cell = state.actorCells.Find(body.nativeNodes[index].entity);
        Array<uint32>& nodes = cell != nullptr ? out.cells.nativeNodes[*cell] : out.mainNodes;
        if (auto pushed = nodes.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// body를 셀로 나눈다. parts가 null이면 셀 번호(state)만 정하고 본문은 만들지 않는다. hlod가 null이
// 아니면 그 HLOD를 보통 셀 뒤에 잇는다. 실패하면 code에 진단을 둔다.
Result<void> RecodeSplit(Allocator& allocator, ObjectRegistry& registry,
                         const TryoutLevelBody& body, Array<level_detail::LevelRecodePart>* parts,
                         level_detail::LevelStreamingSplitState& state,
                         level_detail::TryoutHlodSplit* hlod, SplitBody& out,
                         AssetDiagnosticCode& code) noexcept {
    TryoutSplitHost host(body.streaming);
    state.level = body.level;
    state.hooks = body.streaming.hooks;
    state.host = &host;
    state.enabled = true;
    if (auto copied =
            CopyStreamingDescriptors(body.streaming.descriptors.View(), state.descriptors);
        !copied) {
        return copied;
    }

    state.navigation.SetSource(body.streaming.navigation.View());
    level_detail::LevelRecodeCells cells;
    cells.split = &level_detail::SplitLevelForStreaming;
    cells.user = &state;
    if (hlod != nullptr) {
        cells.split = &level_detail::SplitLevelWithHlod;
        cells.user = &hlod->split;
    }

    cells.parts = parts;
    cells.splitOnly = parts == nullptr;
    auto split = level_detail::RecodeLevelBodyCooked(
        allocator, registry, body.level, body.bytes.View(),
        WorldBodyTables{body.types.View(), body.subobjects.View()},
        level_detail::TryoutLevelRegistryContext, level_detail::TryoutLevelCopyUse, out.main,
        out.report, nullptr, nullptr, nullptr, &cells);
    // host는 이 함수에서만 산다.
    state.host = nullptr;
    code = out.report.code != AssetDiagnosticCode::None ? out.report.code : host.Code();
    return split;
}

// body를 한 번 나눈다. withHlod면 떠 둔 HLOD도 잇고, 그 HLOD 때문에 실패했을 수 있으면
// hlodReached가 참이다.
Result<void> SplitOnce(Allocator& allocator, ObjectRegistry& registry, const TryoutLevelBody& body,
                       bool withHlod, bool reports, SplitBody& out, AssetDiagnosticCode& code,
                       bool& hlodReached) noexcept {
    hlodReached = false;
    level_detail::LevelStreamingSplitState state(allocator);
    level_detail::TryoutHlodSplit hlod(allocator, body.level, body.streaming.hlod, state);
    hlod.split.reports = reports;
    if (withHlod) {
        NamePool* const names = registry.Names();
        if (names == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        if (auto opened = hlod.Open(*names); !opened) {
            return opened;
        }
    }

    Array<level_detail::LevelRecodePart> parts(allocator);
    auto split = RecodeSplit(allocator, registry, body, &parts, state, withHlod ? &hlod : nullptr,
                             out, code);
    hlodReached = hlod.split.reached;
    if (split && withHlod) {
        split = level_detail::CheckHlodParts(hlod.split, parts.View());
    }

    if (split) {
        split = TakeCells(allocator, state, parts, out.cells);
    }

    if (split) {
        split = SplitNativeNodes(body, state, out);
    }

    if (split) {
        split = SplitNavigation(state, out);
    }

    if (split) {
        out.cells.layerTypes = Move(state.layerTypes);
        out.cells.hlodGrids = Move(state.hlodGrids);
    }

    return split;
}

// reports가 거짓이면 굽지 않았거나 낡은 HLOD를 알리지 않는다.
Result<void> SplitTryoutBody(Allocator& allocator, World& tryout, const TryoutLevelBody& body,
                             bool reports, SplitBody& out,
                             AssetDiagnosticCode* diagnostic) noexcept {
    if (diagnostic != nullptr) {
        *diagnostic = AssetDiagnosticCode::None;
    }

    if (tryout.Kind() != WorldKind::Tryout || !body.streaming.enabled) {
        Log::Error(LogTryoutLevelCells,
                   "Level {Level} cannot be split into streaming cells for a {Kind} world; a "
                   "tryout world and a level copied with its streaming data are needed",
                   body.level.value, WorldKindName(tryout.Kind()));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    bool hlodReached = false;
    auto split = SplitOnce(allocator, tryout.Objects(), body, body.streaming.hlod.looked, reports,
                           out, code, hlodReached);
    // 구운 결과가 상했어도 플레이는 막지 않는다. 나누기는 처음부터 다시 한다.
    if (!split && hlodReached && split.Error() != ErrorCode::OutOfMemory) {
        Log::Warning(LogTryoutLevelCells,
                     "HLOD of level {Level} could not be split into streaming cells ({Error}); the "
                     "level is played without it",
                     body.level.value, ErrorCodeName(split.Error()));
        out = SplitBody(allocator);
        split =
            SplitOnce(allocator, tryout.Objects(), body, false, reports, out, code, hlodReached);
    }

    if (split) {
        return split;
    }

    if (diagnostic != nullptr) {
        *diagnostic = code;
    }

    Log::Error(LogTryoutLevelCells,
               "Level {Level} could not be split into streaming cells for tryout: {Error} "
               "(diagnostic {Code})",
               body.level.value, ErrorCodeName(split.Error()), AssetDiagnosticName(code));
    return split;
}

#if ROCKS_WITH_EDITOR_DATA

// 층 에셋 하나를 읽는다. 없는 층은 Editor 종류라 쿠킹처럼 셀 나누기가 뺀다.
Result<TryoutLevelStreaming::Layer> ReadLayer(EditorPackageSet& packages, AssetId level,
                                              AssetId id) noexcept {
    using Out = Result<TryoutLevelStreaming::Layer>;
    auto facts = level_detail::ReadWorldLayer(packages, id);
    if (!facts) {
        return Out::Failure(facts.Error());
    }

    if (!facts.Value().exists) {
        Log::Warning(LogTryoutLevelCells,
                     "Level {Level} world layer {Layer} has no asset; its actors are played "
                     "without the layer",
                     level.value, id.value);
    }

    return Out::Success(
        TryoutLevelStreaming::Layer{id, facts.Value().type, facts.Value().debugColor});
}

// 맵 설정의 층을 순서대로 읽는다.
Result<void> ReadLayers(Allocator& allocator, World& edit, ObjectHandle level,
                        EditorPackageSet& packages, AssetId asset,
                        Array<TryoutLevelStreaming::Layer>& out) noexcept {
    Array<AssetId> ids(allocator);
    if (auto listed = level_detail::ListMapWorldLayers(edit, level, ids); !listed) {
        return listed;
    }

    for (const AssetId& id : ids) {
        auto layer = ReadLayer(packages, asset, id);
        if (!layer) {
            Log::Error(LogTryoutLevelCells,
                       "Level {Level} world layer {Layer} could not be opened for tryout: {Error}",
                       asset.value, id.value, ErrorCodeName(layer.Error()));
            return Result<void>::Failure(layer.Error());
        }

        if (auto pushed = out.TryPushBack(layer.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

#endif

// EncodeLevelStreamingForTryout의 본문이다. source는 바깥 레벨의 스트리밍 행을 얻는 곳이고,
// withHlod면 구운 HLOD도 뜬다.
Result<void> EncodeStreaming(Allocator& allocator, World& edit, ObjectHandle level,
                             const AssetTypeHookTable& hooks, EditorPackageSet& packages,
                             LevelStreamingRowSource source, bool withHlod,
                             TryoutLevelBody& body) noexcept {
    body.streaming.Clear();
    // 셀은 레벨 에셋을 가리켜야 하고(LevelAdoptOptions::streamingCell), 주 Level만 스트리밍한다.
    if (!body.main || body.level == AssetId{}) {
        return Result<void>::Success();
    }

#if ROCKS_WITH_EDITOR_DATA
    // 나누지 않을 레벨은 행을 만들려고 메시를 읽지 않는다.
    bool isStreaming = false;
    if (auto read = edit.With<WorldSettings>(
            edit.LevelWorldSettings(level),
            [&](WorldSettings& settings) noexcept { isStreaming = settings.streaming.enabled; });
        !read) {
        return read;
    }

    if (!isStreaming) {
        return Result<void>::Success();
    }

    // 이미 열려 있던 패키지다(id 순). 층과 안쪽 레벨을 읽으려고 연 것만 끝에서 닫는다.
    Array<AssetId> opened(allocator);
    if (auto reserved = opened.TryReserve(packages.Count()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < packages.Count(); ++index) {
        (void)opened.TryPushBack(packages.At(index).id);
    }

    level_detail::LevelStreamingDraft draft(allocator);
    auto drafted = source == LevelStreamingRowSource::SavedLevel
                       ? level_detail::ReadSavedLevelStreaming(packages, body.level, draft)
                       : level_detail::DraftLevelStreaming(allocator, edit, level, body.level,
                                                           packages, &hooks, draft);
    // 저장본이 스트리밍하지 않는다. 저장된 행을 읽을 때는 패키지를 열지 않으므로 닫을 것이 없다.
    if (drafted && !draft.enabled) {
        return Result<void>::Success();
    }

    if (drafted) {
        AssetId wrong;
        drafted =
            level_detail::CheckWorldLayerAssets(packages, body.level, draft.layers.View(), wrong);
    }

    if (drafted) {
        drafted = ReadLayers(allocator, edit, level, packages, body.level, body.streaming.layers);
    }

    if (drafted) {
        body.streaming.descriptors = Move(draft.descriptors);
        drafted = level_detail::EmbedTryoutLevels(allocator, edit, packages, hooks,
                                                  draft.embeddedLevels.View(),
                                                  draft.standaloneLevels.View(), body);
    }

    if (drafted) {
        drafted = level_detail::ReadTryoutNavigation(allocator, edit, level, packages, body.level,
                                                     body.streaming, body.streaming.navigation);
    }

    if (drafted && withHlod) {
        drafted = level_detail::ReadTryoutHlod(allocator, packages, hooks, body.level,
                                               body.streaming.hlod);
    }

    // 읽은 값은 모두 body에 옮겼다. 열어 두면 다음 Tryout이 파일의 새 저장을 보지 못한다.
    if (auto closed = packages.CloseTemporary(opened.View()); !closed && drafted) {
        drafted = Move(closed);
    }

    if (!drafted) {
        Log::Error(LogTryoutLevelCells,
                   "Level {Level} streaming data could not be copied for tryout: {Error}",
                   body.level.value, ErrorCodeName(drafted.Error()));
        body.streaming.Clear();
        return drafted;
    }

    body.streaming.hooks = &hooks;
    body.streaming.enabled = true;
#else
    (void)allocator;
    (void)edit;
    (void)level;
    (void)hooks;
    (void)packages;
    (void)source;
    (void)withHlod;
#endif
    return Result<void>::Success();
}

// 나눈 셀 하나를 옮긴다.
Result<void> AddOwnerCell(Allocator& allocator, NamePool& names,
                          const WorldStreamingSettings& settings,
                          Span<const StreamingActorDescriptor> descriptors,
                          const StreamingCellPlan& plan, Array<LevelStreamingCell>& out) noexcept {
    LevelStreamingCell cell(allocator);
    auto id = StreamingCellPlanId(allocator, names, settings, plan, SourceCellHlodStage);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    auto rows = HashHlodSourceRows(allocator, descriptors, plan);
    if (!rows) {
        return Result<void>::Failure(rows.Error());
    }

    if (auto named = cell.name.TryAssign(plan.name.View()); !named) {
        return named;
    }

    if (auto copied = cell.layers.TryAppend(plan.layers.View()); !copied) {
        return copied;
    }

    cell.id = id.Value();
    cell.grid = plan.grid;
    cell.spatial = plan.spatial;
    cell.cellBounds = plan.cellBounds;
    cell.contentBounds = plan.contentBounds;
    cell.rowCount = static_cast<uint32>(plan.rows.Size());
    cell.rows = rows.Value();
    return out.TryPushBack(Move(cell));
}

// 나눈 셀을 셀 번호 순으로 옮긴다.
Result<void> ListOwnerCells(Allocator& allocator, World& edit,
                            const level_detail::LevelStreamingSplitState& state,
                            Array<LevelStreamingCell>& out) noexcept {
    NamePool* const names = edit.Objects().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return edit.WithWorldSettings<WorldSettings>(
        [&](WorldSettings& settings) noexcept -> Result<void> {
            for (const StreamingCellPlan& plan : state.partition.cells) {
                if (auto added = AddOwnerCell(allocator, *names, settings.streaming,
                                              state.descriptors.View(), plan, out);
                    !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
}

// level을 뜨고 나눠 셀과 그 번호를 out에 담는다. 스트리밍을 켠 저장된 주 Level이다.
Result<void> SplitForOwners(Allocator& allocator, World& edit, ObjectHandle level,
                            EditorPackageSet& packages, const AssetTypeHookTable& hooks,
                            LevelStreamingRowSource source, LevelStreamingOwners& out) noexcept {
    if (auto synced = SyncLevelsForTryout(edit); !synced) {
        return synced;
    }

    TryoutLevelBody body(allocator);
    if (auto encoded = level_detail::EncodeTryoutLevelBody(allocator, edit, level, body);
        !encoded) {
        return encoded;
    }

    if (auto encoded =
            EncodeStreaming(allocator, edit, level, hooks, packages, source, false, body);
        !encoded) {
        return encoded;
    }

    // 에디터 데이터가 없는 구성은 행을 만들지 않는다.
    if (!body.streaming.enabled) {
        return Result<void>::Success();
    }

    level_detail::LevelStreamingSplitState state(allocator);
    SplitBody unused(allocator);
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    if (auto split =
            RecodeSplit(allocator, edit.Objects(), body, nullptr, state, nullptr, unused, code);
        !split) {
        Log::Error(LogTryoutLevelCells,
                   "Level {Level} could not be split into streaming cells: {Error} (diagnostic "
                   "{Code})",
                   body.level.value, ErrorCodeName(split.Error()), AssetDiagnosticName(code));
        return split;
    }

    Array<LevelStreamingCell> cells(allocator);
    if (auto listed = ListOwnerCells(allocator, edit, state, cells); !listed) {
        return listed;
    }

    out.cells = Move(cells);
    out.layerTypes = Move(state.layerTypes);
    out.actors = Move(state.actorCells);
    out.placements = Move(state.placementCells);
    return Result<void>::Success();
}

} // namespace tryout_level_cells

Result<void> ListLevelStreamingOwners(Allocator& allocator, World& edit, ObjectHandle level,
                                      EditorPackageSet& packages, LevelStreamingRowSource source,
                                      LevelStreamingOwners& out) noexcept {
    using namespace tryout_level_cells;
    out.actors.Clear();
    out.placements.Clear();
    out.cells.Clear();
    out.layerTypes.Clear();
    if (edit.Kind() != WorldKind::Editor || level.IsNull() || !(edit.MainLevel() == level)) {
        Log::Error(LogTryoutLevelCells,
                   "Streaming cells can only be listed for the main level of an editor world "
                   "(world kind {Kind})",
                   WorldKindName(edit.Kind()));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto asset = edit.GetLevelAsset(level);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    bool isStreaming = false;
    if (auto read = edit.WithWorldSettings<WorldSettings>(
            [&](WorldSettings& settings) noexcept { isStreaming = settings.streaming.enabled; });
        !read) {
        return read;
    }

    if (!isStreaming || asset.Value().IsNull()) {
        return Result<void>::Success();
    }

    const AssetTypeHookTable* hooks = packages.Hooks();
    if (hooks == nullptr) {
        Log::Error(LogTryoutLevelCells,
                   "Level {Level} streaming cells cannot be listed without the asset type hooks",
                   asset.Value().value);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return SplitForOwners(allocator, edit, level, packages, *hooks, source, out);
}

Result<void> EncodeLevelStreamingForTryout(Allocator& allocator, World& edit, ObjectHandle level,
                                           const AssetTypeHookTable& hooks,
                                           EditorPackageSet& packages,
                                           TryoutLevelBody& body) noexcept {
    return tryout_level_cells::EncodeStreaming(allocator, edit, level, hooks, packages,
                                               LevelStreamingRowSource::World, true, body);
}

Result<PreparedLevel> PrepareTryoutStreamingLevel(Allocator& allocator, World& tryout,
                                                  const TryoutLevelBody& body,
                                                  TryoutLevelCells& cells,
                                                  TryoutLevelAdoption& report,
                                                  AssetDiagnosticCode* diagnostic) noexcept {
    report = TryoutLevelAdoption{};
    cells = TryoutLevelCells(allocator);
    tryout_level_cells::SplitBody split(allocator);
    if (auto done =
            tryout_level_cells::SplitTryoutBody(allocator, tryout, body, true, split, diagnostic);
        !done) {
        return Result<PreparedLevel>::Failure(done.Error());
    }

    level_detail::TryoutCookedBody cooked;
    cooked.bytes = split.main.bytes.View();
    cooked.tables = WorldBodyTables{split.main.description.types.View(),
                                    split.main.description.subobjects.View()};
    cooked.nativeNodes = split.mainNodes.View();
    ErrorCode nativeError = ErrorCode::None;
    auto prepared = level_detail::PrepareTryoutCookedBody(
        allocator, tryout, body, cooked, level_detail::TryoutLevelAdoptOptions(body), nativeError,
        diagnostic);
    if (!prepared) {
        return prepared;
    }

    prepared.Value().SetNavigationData(Move(split.mainNavigation));
    report.removedActors = split.report.stripped.removedActors;
    report.removedComponents = split.report.stripped.removedComponents;
    report.nativeDataNodes = static_cast<uint32>(split.mainNodes.Size());
    report.nativeDataError = nativeError;
    Log::Info(tryout_level_cells::LogTryoutLevelCells,
              "Level {Level} was split into {Cells} streaming cells for tryout", body.level.value,
              split.cells.records.Size());
    cells = Move(split.cells);
    return prepared;
}

Result<void> RefreshTryoutCells(Allocator& allocator, World& tryout, const TryoutLevelBody& body,
                                TryoutLevelCells& cells) noexcept {
    tryout_level_cells::SplitBody split(allocator);
    if (auto done =
            tryout_level_cells::SplitTryoutBody(allocator, tryout, body, false, split, nullptr);
        !done) {
        return done;
    }

    // 셀 표는 스트리밍 행과 맵 설정만 보고 정하므로 뜰 때마다 같다.
    if (split.cells.records.Size() != cells.records.Size()) {
        Log::Error(tryout_level_cells::LogTryoutLevelCells,
                   "Level {Level} was split into {Now} streaming cells instead of {Before}",
                   body.level.value, split.cells.records.Size(), cells.records.Size());
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    cells = Move(split.cells);
    return Result<void>::Success();
}

Result<PreparedLevel> PrepareTryoutCell(Allocator& allocator, World& tryout,
                                        const TryoutLevelBody& body, const TryoutLevelCells& cells,
                                        uint32 cell, AssetDiagnosticCode* diagnostic) noexcept {
    if (cell >= cells.records.Size()) {
        return Result<PreparedLevel>::Failure(ErrorCode::InvalidArgument);
    }

    const StreamingCellRecord& record = cells.records[cell];
    level_detail::TryoutCookedBody cooked;
    cooked.bytes = cells.bodies[cell].View();
    cooked.tables = WorldBodyTables{record.bodyTypes.View(), record.bodySubobjects.View()};
    cooked.nativeNodes = cells.nativeNodes[cell].View();
    // 셀을 다시 나눠도 준비한 셀이 바뀌지 않게 사본을 넘긴다.
    Array<uint8> navigation(allocator);
    if (auto copied = navigation.TryAppend(cells.navigation[cell].View()); !copied) {
        return Result<PreparedLevel>::Failure(copied.Error());
    }

    // 조명 자료와 레벨 자리는 주 Level이 가진다.
    LevelAdoptOptions adopt;
    adopt.levelAsset = body.level;
    adopt.streamingCell = static_cast<int32>(cell);
    adopt.baseNavigation = record.baseNavigation;
    // 쿠킹한 셀과 같다(Docs/Design/Hlod 7.5절).
    adopt.hasNetKey = !record.hlod;
    // 원인은 읽은 자리에서 로그로 남긴다.
    ErrorCode nativeError = ErrorCode::None;
    auto prepared = level_detail::PrepareTryoutCookedBody(allocator, tryout, body, cooked,
                                                          Move(adopt), nativeError, diagnostic);
    if (prepared) {
        prepared.Value().SetNavigationData(Move(navigation));
    }

    return prepared;
}

} // namespace rocks
