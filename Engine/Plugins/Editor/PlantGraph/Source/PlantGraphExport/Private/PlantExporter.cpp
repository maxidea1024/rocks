// 식물 그래프들을 차례로 내보낸다(Docs/Design/Foliage 19.4, 19.5절).
#include "PlantAssetAccess.h"
#include "PlantBarkExport.h"
#include "PlantNodeExport.h"
#include "PlantRecordKeeping.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphClone.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraphExport/PlantExporter.h>

namespace rocks::plant {

namespace {

// 만들 에셋 하나의 경로와 그것을 만드는 노드다.
struct PlannedPath {
    explicit PlannedPath(Allocator& allocator) noexcept : key(allocator), path(allocator) {
    }

    String key;
    String path;
    // ExportRun::items_의 색인이다.
    usize item = 0;
};

// 그래프에서 복사한 내용이다. 에셋을 열면 빌린 그래프를 쓸 수 없다.
struct GraphContent {
    explicit GraphContent(Allocator& allocator) noexcept
        : document(allocator), exports(allocator), sheets(allocator), sheetUses(allocator),
          records(allocator), sheetRecords(allocator) {
    }

    // index번째 Export 노드가 at번째 시트를 쓰는지다.
    bool UsesSheet(usize index, usize at) const noexcept {
        for (const SheetUse& use : sheetUses) {
            if (use.exportNode == index && use.sheet == at) {
                return true;
            }
        }

        return false;
    }

    struct SheetUse {
        usize exportNode = 0;
        usize sheet = 0;
    };

    ObjectHandle graph{};
    nodegraph::GraphDocument document;
    Array<PlantExportNode> exports;
    // exports가 쓰는 시트다. 하나씩만 든다.
    Array<PlantBarkSheetNode> sheets;
    Array<SheetUse> sheetUses;
    Array<PlantExportRecord> records;
    Array<PlantBarkRecord> sheetRecords;
};

// 그림을 넣을 머티리얼과 그것을 고른 시트다.
struct PlannedMaterial {
    AssetId material{};
    // ExportRun::items_의 색인이다.
    usize item = 0;
};

// 이번에 만들 기록이다.
struct RecordUpdates {
    explicit RecordUpdates(Allocator& allocator) noexcept : exports(allocator), sheets(allocator) {
    }

    Array<PlantExportRecord> exports;
    Array<PlantBarkRecord> sheets;
};

Result<void> SetProblem(PlantExportItem& item, StringView text, ErrorCode error) noexcept {
    StringBuilder line(item.problem.GetAllocator());
    if (auto made = line.TryAppendFormat("{} ({})", text, ErrorCodeName(error)); !made) {
        return made;
    }

    return item.problem.TryAssign(line.View());
}

class ExportRun {
public:
    ExportRun(AssetService& service, const AssetDatabaseLock* lock,
              const PlantExportOptions& options, Array<PlantExportItem>& items) noexcept
        : service_(service), packages_(service.Packages()), lock_(lock), options_(options),
          items_(items), allocator_(items.GetAllocator()), first_(items.Size()),
          nodes_(allocator_, *packages_.Registry().Names()), paths_(allocator_),
          materials_(allocator_), before_(allocator_) {
    }

    Result<void> Run(Span<const AssetId> graphs) noexcept {
        if (auto made = nodes_.Initialize(); !made) {
            return made;
        }

        if (auto listed = packages_.CollectOpen(before_); !listed) {
            return listed;
        }

        // 겹친 경로는 하나라도 쓰기 전에 찾는다.
        auto step = Result<void>::Success();
        for (usize index = 0; step && index < graphs.Size(); ++index) {
            step = Plan(graphs[index]);
            step = Close(Move(step));
        }

        if (step) {
            step = FindConflicts();
        }

        if (step) {
            step = FindSharedMaterials();
        }

        // 그래프 하나의 노드들은 이어져 있다.
        for (usize index = first_; step && index < items_.Size();) {
            usize end = index + 1;
            while (end < items_.Size() && items_[end].graph == items_[index].graph) {
                ++end;
            }

            step = Close(Export(index, end));
            index = end;
        }

        return step;
    }

private:
    Result<void> Close(Result<void>&& step) noexcept {
        auto closed = packages_.DiscardOpened(before_.View());
        return step ? Move(closed) : Move(step);
    }

    Result<void> Read(AssetId id, GraphContent& out) noexcept {
        auto package = packages_.Open(id);
        if (!package) {
            return Result<void>::Failure(package.Error());
        }

        ObjectRegistry& registry = packages_.Registry();
        auto graph = registry.FindChild(packages_.Access(), package.Value(), "");
        if (!graph) {
            return Result<void>::Failure(graph.Error());
        }

        out.graph = graph.Value();
        if (auto read = ReadPlantAsset<PlantGraph>(
                registry, packages_.Access(), out.graph,
                [&](const PlantGraph& value) noexcept -> Result<void> {
                    auto copied = CopyPlantRecords(value.exports, out.records);
                    if (copied) {
                        copied = CopyPlantRecords(value.barkSheets, out.sheetRecords);
                    }

                    return !copied ? Move(copied)
                                   : nodegraph::CloneGraphDocument(value.document, out.document);
                });
            !read) {
            return read;
        }

        if (auto listed =
                ListPlantExports(nodes_, registry, packages_.Access(), out.document, out.exports);
            !listed) {
            return listed;
        }

        return ListSheets(out);
    }

    Result<void> ListSheets(GraphContent& out) noexcept {
        for (usize index = 0; index < out.exports.Size(); ++index) {
            Array<PlantBarkSheetNode> found(allocator_);
            if (auto listed = ListPlantBarkSheets(nodes_, packages_.Registry(), packages_.Access(),
                                                  out.document, out.exports[index].node, found);
                !listed) {
                return listed;
            }

            for (PlantBarkSheetNode& sheet : found) {
                usize at = 0;
                while (at < out.sheets.Size() && out.sheets[at].node != sheet.node) {
                    ++at;
                }

                auto added = out.sheetUses.TryPushBack({.exportNode = index, .sheet = at});
                if (added && at == out.sheets.Size()) {
                    added = out.sheets.TryPushBack(Move(sheet));
                }

                if (!added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    // 어디에도 없으면 비운다.
    Result<void> NameGraph(AssetId graph, String& out) noexcept {
        if (auto entry = service_.Index().FindById(graph); entry) {
            return out.TryAssign(entry.Value()->path.View());
        }

        const EditorPackageInfo* const info = packages_.Find(graph);
        return info != nullptr ? out.TryAssign(info->logicalPath.View()) : Result<void>::Success();
    }

    Result<PlantExportItem*> AddItem(AssetId graph) noexcept {
        using Out = Result<PlantExportItem*>;
        PlantExportItem item(allocator_);
        item.graph = graph;
        if (auto named = NameGraph(graph, item.graphPath); !named) {
            return Out::Failure(named.Error());
        }

        auto added = items_.TryPushBack(Move(item));
        return added ? Out::Success(&items_.Last()) : Out::Failure(added.Error());
    }

    Result<void> Plan(AssetId graph) noexcept {
        for (usize index = first_; index < items_.Size(); ++index) {
            if (items_[index].graph == graph) {
                return Result<void>::Success();
            }
        }

        GraphContent content(allocator_);
        auto read = Read(graph, content);
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        if (!read || content.exports.IsEmpty()) {
            auto item = AddItem(graph);
            if (!item) {
                return Result<void>::Failure(item.Error());
            }

            if (!read) {
                return SetProblem(*item.Value(), "the plant graph cannot be opened", read.Error());
            }

            item.Value()->state = PlantExportState::NoExportNode;
            return Result<void>::Success();
        }

        if (auto planned = PlanSheets(graph, content); !planned) {
            return planned;
        }

        for (const PlantExportNode& node : content.exports) {
            auto item = AddItem(graph);
            if (!item) {
                return Result<void>::Failure(item.Error());
            }

            item.Value()->node = node.node;
            if (node.error != ErrorCode::None) {
                continue;
            }

            if (auto planned = PlanPaths(items_.Size() - 1, node.settings); !planned) {
                return planned;
            }
        }

        return Result<void>::Success();
    }

    Result<void> PlanSheets(AssetId graph, const GraphContent& content) noexcept {
        Array<bool> isExported(allocator_);
        for (usize index = 0; !content.sheets.IsEmpty() && index < content.exports.Size();
             ++index) {
            auto hasPlace = HasPlace(graph, content, content.exports[index]);
            if (!hasPlace) {
                return Result<void>::Failure(hasPlace.Error());
            }

            if (auto added = isExported.TryPushBack(hasPlace.Value()); !added) {
                return added;
            }
        }

        for (usize at = 0; at < content.sheets.Size(); ++at) {
            if (auto planned =
                    PlanSheet(graph, content.sheets[at], IsSheetUsed(content, isExported, at));
                !planned) {
                return planned;
            }
        }

        return Result<void>::Success();
    }

    // 굽지 않을 시트는 다른 것과 겹치지 않는다.
    Result<void> PlanSheet(AssetId graph, const PlantBarkSheetNode& sheet, bool isUsed) noexcept {
        auto item = AddItem(graph);
        if (!item) {
            return Result<void>::Failure(item.Error());
        }

        PlantExportItem& added = *item.Value();
        added.node = sheet.node;
        if (auto named = NamePlantBark(packages_.Layout(), added.graphPath.View(), sheet.settings,
                                       added.sheetPath);
            !named) {
            return named;
        }

        if (!isUsed || sheet.error != ErrorCode::None) {
            return Result<void>::Success();
        }

        const usize index = items_.Size() - 1;
        const AssetId material = sheet.settings.material.asset;
        if (!material.IsNull()) {
            if (auto kept = materials_.TryPushBack({.material = material, .item = index}); !kept) {
                return kept;
            }
        }

        // 띠마다 같은 채널이 있어도 그림은 하나다.
        Array<const PlantBarkTexture*> planned(allocator_);
        for (const PlantBarkStrip& strip : sheet.settings.strips) {
            for (const PlantBarkTexture& texture : strip.textures) {
                bool isPlanned = false;
                for (const PlantBarkTexture* const other : planned) {
                    isPlanned = isPlanned || texture.IsSameChannel(*other);
                }

                if (isPlanned) {
                    continue;
                }

                StringBuilder path(allocator_);
                auto step =
                    path.TryAppendFormat("{}_{}", added.sheetPath, PlantBarkChannelName(texture));
                if (step) {
                    step = planned.TryPushBack(&texture);
                }

                if (step) {
                    step = PlanPath(index, path.View());
                }

                if (!step) {
                    return step;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> PlanPaths(usize item, const PlantExportSettings& settings) noexcept {
        PlantExportTargets targets(allocator_);
        const PlantTargetRequest request{.graph = items_[item].graphPath.View(),
                                         .settings = settings};
        // 쓸 수 없는 경로는 내보낼 때 알린다.
        if (auto named = NamePlantExport(service_, request, targets);
            !named || targets.problem.issue != PlantExportIssue::None) {
            return named || named.Error() != ErrorCode::OutOfMemory ? Result<void>::Success()
                                                                    : Move(named);
        }

        const bool isSkeletal = settings.meshType == PlantExportMeshType::Skeletal;
        const PlantExportTarget* const made[] = {
            &targets.mesh, isSkeletal ? &targets.skeleton : nullptr,
            isSkeletal && settings.collision != PlantCollisionMode::None ? &targets.physics
                                                                         : nullptr};
        for (const PlantExportTarget* const target : made) {
            if (target == nullptr) {
                continue;
            }

            if (auto planned = PlanPath(item, target->path.View()); !planned) {
                return planned;
            }
        }

        return Result<void>::Success();
    }

    // 쓸 수 없는 경로는 내보낼 때 알린다.
    Result<void> PlanPath(usize item, StringView path) noexcept {
        auto parsed = packages_.Layout().ParsePath(path);
        if (!parsed) {
            return parsed.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(parsed.Error())
                                                            : Result<void>::Success();
        }

        PlannedPath planned(allocator_);
        planned.item = item;
        auto step = planned.key.TryAssign(parsed.Value().Key());
        if (step) {
            step = planned.path.TryAssign(path);
        }

        return step ? paths_.TryPushBack(Move(planned)) : Move(step);
    }

    // 머티리얼 하나를 시트 둘이 쓰면 서로의 그림을 덮는다.
    Result<void> FindSharedMaterials() noexcept {
        for (const PlannedMaterial& planned : materials_) {
            bool isShared = false;
            for (const PlannedMaterial& other : materials_) {
                isShared =
                    isShared || (other.item != planned.item && other.material == planned.material);
            }

            PlantExportItem& item = items_[planned.item];
            if (!isShared || !item.problem.IsEmpty()) {
                continue;
            }

            if (auto assigned = item.problem.TryAssign(
                    "another Bark Sheet node puts its textures in the same material");
                !assigned) {
                return assigned;
            }
        }

        return Result<void>::Success();
    }

    Result<void> FindConflicts() noexcept {
        paths_.Sort([](const PlannedPath& left, const PlannedPath& right) noexcept {
            return StringView::CompareBytes(left.key.View(), right.key.View()) < 0;
        });
        for (usize index = 1; index < paths_.Size(); ++index) {
            if (paths_[index].key.View() != paths_[index - 1].key.View()) {
                continue;
            }

            for (const usize place : {index - 1, index}) {
                PlantExportItem& item = items_[paths_[place].item];
                if (!item.problem.IsEmpty()) {
                    continue;
                }

                StringBuilder line(allocator_);
                auto step = line.TryAppendFormat("{}: {} makes the same asset", paths_[place].path,
                                                 item.IsBarkSheet() ? "another bark texture or mesh"
                                                                    : "another Export node");
                if (step) {
                    step = item.problem.TryAssign(line.View());
                }

                if (!step) {
                    return step;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> Export(usize begin, usize end) noexcept {
        if (items_[begin].node == Guid{}) {
            return Result<void>::Success();
        }

        const AssetId id = items_[begin].graph;
        GraphContent content(allocator_);
        if (auto read = Read(id, content); !read) {
            return read.Error() == ErrorCode::OutOfMemory
                       ? Move(read)
                       : SetProblem(items_[begin], "the plant graph cannot be opened",
                                    read.Error());
        }

        const bool wasClean = !packages_.Find(id)->HasUnsavedContent();
        RecordUpdates updates(allocator_);
        auto step = BakeSheets(content, begin, end, updates);
        PlantGraphRunner runner(allocator_);
        for (const PlantExportNode& node : content.exports) {
            PlantExportItem* const item = ItemOf(node.node, begin, end);
            if (!step) {
                break;
            }

            if (item != nullptr && item->problem.IsEmpty()) {
                step = ExportNode(content, node, runner, *item, updates.exports);
            }
        }

        // 취소해도 이미 쓴 것은 적는다.
        if (options_.isCheck) {
            return step;
        }

        auto recorded = Record(id, content, updates, wasClean, items_[begin]);
        return step ? Move(recorded) : Move(step);
    }

    PlantExportItem* ItemOf(const Guid& node, usize begin, usize end) noexcept {
        for (usize at = begin; at < end; ++at) {
            if (items_[at].node == node) {
                return &items_[at];
            }
        }

        return nullptr;
    }

    // node의 메시를 쓸 자리가 있는지다. 연 것은 닫지 않는다. 오류: 할당 실패.
    Result<bool> HasPlace(AssetId graph, const GraphContent& content,
                          const PlantExportNode& node) noexcept {
        String path(allocator_);
        if (auto named = NameGraph(graph, path); !named) {
            return Result<bool>::Failure(named.Error());
        }

        if (node.error != ErrorCode::None) {
            return Result<bool>::Success(false);
        }

        PlantExportTargets targets(allocator_);
        const PlantTargetRequest request{
            .graph = path.View(),
            .settings = node.settings,
            .record = FindPlantRecord(content.records, node.node),
            .needsPhysics = node.settings.meshType == PlantExportMeshType::Skeletal &&
                            node.settings.collision != PlantCollisionMode::None};
        auto found = FindPlantExportTargets(service_, request, targets);
        if (!found && found.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(found.Error());
        }

        return Result<bool>::Success(found && targets.problem.issue == PlantExportIssue::None &&
                                     !targets.isSkipped);
    }

    // 내보낼 노드들이 쓰는 시트를 굽는다. 모두 본 뒤에 첫 그림을 굽는다.
    Result<void> BakeSheets(const GraphContent& content, usize begin, usize end,
                            RecordUpdates& updates) noexcept {
        if (content.sheets.IsEmpty()) {
            return Result<void>::Success();
        }

        Array<AssetId> before(allocator_);
        if (auto listed = packages_.CollectOpen(before); !listed) {
            return listed;
        }

        auto step = BakeOpenSheets(content, begin, end, updates);
        auto closed = packages_.DiscardOpened(before.View());
        return step ? Move(closed) : Move(step);
    }

    Result<void> BakeOpenSheets(const GraphContent& content, usize begin, usize end,
                                RecordUpdates& updates) noexcept {
        Array<bool> isExported(allocator_);
        for (const PlantExportNode& node : content.exports) {
            const PlantExportItem* const item = ItemOf(node.node, begin, end);
            auto hasPlace = item != nullptr && item->problem.IsEmpty()
                                ? HasPlace(item->graph, content, node)
                                : Result<bool>::Success(false);
            if (!hasPlace) {
                return Result<void>::Failure(hasPlace.Error());
            }

            if (auto added = isExported.TryPushBack(hasPlace.Value()); !added) {
                return added;
            }
        }

        // 시트마다 하나이고, 굽지 않을 것은 비었다.
        Array<UniquePtr<PlantBarkExport>> works(allocator_);
        for (usize at = 0; at < content.sheets.Size(); ++at) {
            PlantExportItem* const item = ItemOf(content.sheets[at].node, begin, end);
            UniquePtr<PlantBarkExport> work;
            if (item != nullptr && item->problem.IsEmpty() &&
                IsSheetUsed(content, isExported, at)) {
                const PlantBarkExport::Settings settings{
                    .service = service_,
                    .lock = lock_,
                    .options = options_,
                    .sheet = content.sheets[at],
                    .record = SheetRecord(content, content.sheets[at].node, item->graph)};
                auto made =
                    UniquePtr<PlantBarkExport>::TryMake(allocator_, settings, *item, allocator_);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                work = Move(made.Value());
                if (auto checked = work->Check(); !checked) {
                    return checked;
                }
            }

            if (auto added = works.TryPushBack(Move(work)); !added) {
                return added;
            }

            if (auto told = FailUsers(content, at, item, begin, end, isExported); !told) {
                return told;
            }
        }

        for (usize at = 0; at < works.Size(); ++at) {
            PlantExportItem* const item = ItemOf(content.sheets[at].node, begin, end);
            if (item == nullptr || !item->problem.IsEmpty()) {
                continue;
            }

            if (!works[at] || !IsSheetUsed(content, isExported, at)) {
                item->state = PlantExportState::Skipped;
                continue;
            }

            auto baked = works[at]->Bake();
            // 취소해도 이미 쓴 것은 적는다.
            if (works[at]->HasRecord()) {
                PlantBarkRecord copy(allocator_);
                auto kept = CopyPlantRecord(works[at]->Record(), copy);
                if (kept) {
                    kept = updates.sheets.TryPushBack(Move(copy));
                }

                if (!kept) {
                    return kept;
                }
            }

            if (baked) {
                baked = FailUsers(content, at, item, begin, end, isExported);
            }

            if (!baked) {
                return baked;
            }
        }

        return Result<void>::Success();
    }

    // 그래프를 복사하면 원래 그래프의 기록이 따라온다. 그 그림은 이 그래프의 것이 아니다.
    static const PlantBarkRecord* SheetRecord(const GraphContent& content, const Guid& node,
                                              AssetId graph) noexcept {
        const PlantBarkRecord* const record = FindPlantRecord(content.sheetRecords, node);
        return record != nullptr && record->graph == graph.value ? record : nullptr;
    }

    static bool IsSheetUsed(const GraphContent& content, const Array<bool>& isExported,
                            usize sheet) noexcept {
        for (usize index = 0; index < isExported.Size(); ++index) {
            if (isExported[index] && content.UsesSheet(index, sheet)) {
                return true;
            }
        }

        return false;
    }

    // 시트가 실패했으면 그것을 쓰는 노드도 실패한다.
    Result<void> FailUsers(const GraphContent& content, usize sheet, const PlantExportItem* failed,
                           usize begin, usize end, Array<bool>& isExported) noexcept {
        if (failed == nullptr || failed->problem.IsEmpty()) {
            return Result<void>::Success();
        }

        for (usize index = 0; index < content.exports.Size(); ++index) {
            PlantExportItem* const item = ItemOf(content.exports[index].node, begin, end);
            if (item == nullptr || !item->problem.IsEmpty() || !content.UsesSheet(index, sheet)) {
                continue;
            }

            isExported[index] = false;
            if (auto assigned = item->problem.TryAssign("its bark sheet cannot be baked");
                !assigned) {
                return assigned;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ExportNode(const GraphContent& content, const PlantExportNode& node,
                            PlantGraphRunner& runner, PlantExportItem& item,
                            Array<PlantExportRecord>& updates) noexcept {
        // 그래프는 기록할 때까지 열어 둔다.
        Array<AssetId> before(allocator_);
        if (auto listed = packages_.CollectOpen(before); !listed) {
            return listed;
        }

        const PlantNodeExport::Settings settings{.service = service_,
                                                 .lock = lock_,
                                                 .options = options_,
                                                 .nodes = nodes_,
                                                 .runner = runner,
                                                 .document = content.document,
                                                 .node = node,
                                                 .record =
                                                     FindPlantRecord(content.records, node.node)};
        PlantNodeExport work(settings, item, allocator_);
        auto done = work.Run();
        if (work.HasRecord()) {
            PlantExportRecord copy(allocator_);
            auto kept = CopyPlantRecord(work.Record(), copy);
            if (kept) {
                kept = updates.TryPushBack(Move(copy));
            }

            if (!kept) {
                return kept;
            }
        }

        auto closed = packages_.DiscardOpened(before.View());
        return done ? Move(closed) : Move(done);
    }

    // records 가운데 문서에 남은 노드의 것이다.
    template <class Entry>
    Result<void> KeepKnown(const GraphContent& content, const Array<Entry>& records,
                           Array<Guid>& nodes) noexcept {
        for (const Entry& record : records) {
            bool isKnown = false;
            for (const nodegraph::Graph& graph : content.document.graphs) {
                for (const nodegraph::GraphNode& node : graph.nodes) {
                    isKnown = isKnown || node.id == record.node;
                }
            }

            if (isKnown) {
                if (auto added = nodes.TryPushBack(record.node); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> Record(AssetId id, const GraphContent& content, const RecordUpdates& updates,
                        bool wasClean, PlantExportItem& item) noexcept {
        Array<Guid> nodes(allocator_);
        // 바뀔 것이 없으면 읽기 전용인 그래프도 탓하지 않는다.
        RecordUpdates preview(allocator_);
        auto copied = KeepKnown(content, content.records, nodes);
        if (copied) {
            copied = KeepKnown(content, content.sheetRecords, nodes);
        }

        if (copied) {
            copied = CopyPlantRecords(content.records, preview.exports);
        }

        if (copied) {
            copied = CopyPlantRecords(content.sheetRecords, preview.sheets);
        }

        if (!copied) {
            return copied;
        }

        const auto update = [&](Array<PlantExportRecord>& exports,
                                Array<PlantBarkRecord>& sheets) noexcept -> Result<bool> {
            auto changed = UpdatePlantRecords(exports, nodes.View(), updates.exports);
            if (!changed) {
                return changed;
            }

            auto baked = UpdatePlantRecords(sheets, nodes.View(), updates.sheets);
            return baked ? Result<bool>::Success(changed.Value() || baked.Value()) : Move(baked);
        };
        auto changes = update(preview.exports, preview.sheets);
        if (!changes) {
            return Result<void>::Failure(changes.Error());
        }

        if (!changes.Value()) {
            return Result<void>::Success();
        }

        auto step = packages_.CheckWritable(id, nullptr);
        if (step) {
            step = EditPlantAsset<PlantGraph>(
                packages_.Registry(), packages_.Access(), content.graph,
                [&](PlantGraph& graph) noexcept {
                    auto updated = update(graph.exports, graph.barkSheets);
                    return updated ? Result<void>::Success()
                                   : Result<void>::Failure(updated.Error());
                });
        }

        if (step) {
            step = packages_.MarkDirty(id);
        }

        if (step && wasClean) {
            step = packages_.Save(id, *lock_, EditorSaveOptions{}, nullptr, nullptr);
        }

        if (step || step.Error() == ErrorCode::OutOfMemory) {
            return step;
        }

        StringBuilder line(allocator_);
        String warning(allocator_);
        auto warned = line.TryAppendFormat("{} cannot keep a record of this export ({}), so the "
                                           "next export cannot tell what was edited",
                                           item.graphPath, ErrorCodeName(step.Error()));
        if (warned) {
            warned = warning.TryAssign(line.View());
        }

        return warned ? item.warnings.TryPushBack(Move(warning)) : Move(warned);
    }

    AssetService& service_;
    EditorPackageSet& packages_;
    const AssetDatabaseLock* lock_;
    const PlantExportOptions& options_;
    Array<PlantExportItem>& items_;
    Allocator& allocator_;
    usize first_;
    PlantGraphNodeRegistry nodes_;
    Array<PlannedPath> paths_;
    Array<PlannedMaterial> materials_;
    Array<AssetId> before_;
};

} // namespace

Result<void> ExportPlantGraphs(AssetService& service, const AssetDatabaseLock* lock,
                               Span<const AssetId> graphs, const PlantExportOptions& options,
                               Array<PlantExportItem>& items) noexcept {
    if (lock == nullptr && !options.isCheck) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ExportRun(service, lock, options, items).Run(graphs);
}

} // namespace rocks::plant
