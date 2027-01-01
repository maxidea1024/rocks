// 식물 그래프들을 차례로 내보낸다(Docs/Design/Foliage 19.4, 19.5절).
#include "PlantAssetAccess.h"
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
        : document(allocator), exports(allocator), records(allocator) {
    }

    ObjectHandle graph{};
    nodegraph::GraphDocument document;
    Array<PlantExportNode> exports;
    Array<PlantExportRecord> records;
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
          before_(allocator_) {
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
                    for (const PlantExportRecord& record : value.exports) {
                        PlantExportRecord copy(allocator_);
                        if (auto copied = CopyPlantRecord(record, copy); !copied) {
                            return copied;
                        }

                        if (auto added = out.records.TryPushBack(Move(copy)); !added) {
                            return added;
                        }
                    }

                    return nodegraph::CloneGraphDocument(value.document, out.document);
                });
            !read) {
            return read;
        }

        return ListPlantExports(nodes_, registry, packages_.Access(), out.document, out.exports);
    }

    Result<PlantExportItem*> AddItem(AssetId graph) noexcept {
        using Out = Result<PlantExportItem*>;
        PlantExportItem item(allocator_);
        item.graph = graph;
        if (auto entry = service_.Index().FindById(graph); entry) {
            if (auto named = item.graphPath.TryAssign(entry.Value()->path.View()); !named) {
                return Out::Failure(named.Error());
            }
        } else if (const EditorPackageInfo* const info = packages_.Find(graph); info != nullptr) {
            if (auto named = item.graphPath.TryAssign(info->logicalPath.View()); !named) {
                return Out::Failure(named.Error());
            }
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

    Result<void> PlanPaths(usize item, const PlantExportSettings& settings) noexcept {
        PlantExportTargets targets(allocator_);
        const PlantTargetRequest request{.graph = items_[item].graphPath.View(),
                                         .settings = settings};
        // 쓸 수 없는 경로는 내보낼 때 알린다.
        if (auto named = NamePlantExport(service_, request, targets);
            !named || targets.issue != PlantExportIssue::None) {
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

            auto parsed = packages_.Layout().ParsePath(target->path.View());
            if (!parsed) {
                return Result<void>::Failure(parsed.Error());
            }

            PlannedPath planned(allocator_);
            planned.item = item;
            auto step = planned.key.TryAssign(parsed.Value().Key());
            if (step) {
                step = planned.path.TryAssign(target->path.View());
            }

            if (step) {
                step = paths_.TryPushBack(Move(planned));
            }

            if (!step) {
                return step;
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
                auto step = line.TryAppendFormat("{}: another Export node makes the same asset",
                                                 paths_[place].path);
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
        PlantGraphRunner runner(allocator_);
        Array<PlantExportRecord> updates(allocator_);
        auto step = Result<void>::Success();
        for (const PlantExportNode& node : content.exports) {
            usize at = begin;
            while (at < end && !(items_[at].node == node.node)) {
                ++at;
            }

            if (at == end || !items_[at].problem.IsEmpty()) {
                continue;
            }

            step = ExportNode(content, node, runner, items_[at], updates);
            if (!step) {
                break;
            }
        }

        // 취소해도 이미 쓴 것은 적는다.
        if (options_.isCheck) {
            return step;
        }

        auto recorded = Record(id, content, updates.View(), wasClean, items_[begin]);
        return step ? Move(recorded) : Move(step);
    }

    Result<void> ExportNode(const GraphContent& content, const PlantExportNode& node,
                            PlantGraphRunner& runner, PlantExportItem& item,
                            Array<PlantExportRecord>& updates) noexcept {
        // 그래프는 기록할 때까지 열어 둔다.
        Array<AssetId> before(allocator_);
        if (auto listed = packages_.CollectOpen(before); !listed) {
            return listed;
        }

        const PlantNodeExport::Settings settings{
            .service = service_,
            .lock = lock_,
            .options = options_,
            .nodes = nodes_,
            .runner = runner,
            .document = content.document,
            .node = node,
            .record = FindPlantRecord(content.records.View(), node.node)};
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

    Result<void> Record(AssetId id, const GraphContent& content,
                        Span<const PlantExportRecord> updates, bool wasClean,
                        PlantExportItem& item) noexcept {
        Array<Guid> nodes(allocator_);
        for (const PlantExportNode& node : content.exports) {
            if (auto added = nodes.TryPushBack(node.node); !added) {
                return added;
            }
        }

        // 바뀔 것이 없으면 읽기 전용인 그래프도 탓하지 않는다.
        Array<PlantExportRecord> preview(allocator_);
        for (const PlantExportRecord& record : content.records) {
            PlantExportRecord copy(allocator_);
            if (auto copied = CopyPlantRecord(record, copy); !copied) {
                return copied;
            }

            if (auto added = preview.TryPushBack(Move(copy)); !added) {
                return added;
            }
        }

        auto changes = UpdatePlantRecords(preview, nodes.View(), updates);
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
                    auto updated = UpdatePlantRecords(graph.exports, nodes.View(), updates);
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
                                           "next export cannot tell which materials were edited",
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
