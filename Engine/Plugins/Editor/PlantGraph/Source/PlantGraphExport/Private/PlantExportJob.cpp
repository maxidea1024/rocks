// 식물 그래프들을 차례로 내보낸다(Docs/Design/Foliage 19.4, 19.5, 21.7절).
#include "PlantAssetAccess.h"
#include "PlantBarkExport.h"
#include "PlantNodeExport.h"
#include "PlantOpenedPackages.h"
#include "PlantRecordKeeping.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraphExport/PlantExportJob.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <PlantGraphTools/Parameters/PlantResolvedDocument.h>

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
        : resolved(allocator), problems(allocator), exports(allocator), sheets(allocator),
          sheetUses(allocator), records(allocator), sheetRecords(allocator) {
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
    // 밖으로 낸 값을 넣은 문서와 넣다가 찾은 문제다.
    PlantResolvedDocument resolved;
    Array<PlantGraphProblem> problems;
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

// 그래프를 읽지 못한 까닭이다. 밖으로 낸 값을 넣지 못했으면 problems에 그 노드가 있다.
Result<void> SetReadProblem(PlantExportItem& item, Span<const PlantGraphProblem> problems,
                            ErrorCode error) noexcept {
    for (const PlantGraphProblem& problem : problems) {
        if (problem.IsWarning()) {
            continue;
        }

        StringBuilder line(item.problem.GetAllocator());
        if (auto made = line.TryAppendFormat("node {}: {}", problem.node,
                                             PlantGraphProblemMessage(problem.kind));
            !made) {
            return made;
        }

        return item.problem.TryAssign(line.View());
    }

    return SetProblem(item, "the plant graph cannot be opened", error);
}

} // namespace

class PlantExportJob::State {
public:
    State(AssetService& service, const AssetDatabaseLock* lock, const PlantExportOptions& options,
          Array<PlantExportItem>& items) noexcept
        : service_(service), packages_(service.Packages()), lock_(lock), options_(options),
          items_(items), allocator_(items.GetAllocator()), first_(items.Size()),
          nodes_(allocator_, *packages_.Registry().Names()), graphs_(allocator_),
          chosen_(allocator_), paths_(allocator_), materials_(allocator_),
          opened_(packages_, allocator_), changed_(allocator_), unsaved_(allocator_) {
    }

    ~State() noexcept {
        if (stage_ != Stage::Done) {
            work_.Reset();
            (void)opened_.CloseFrom(0);
        }
    }

    Result<void> Start(Span<const AssetId> graphs, Span<const Guid> chosen) noexcept {
        auto kept = chosen_.TryAppend(chosen);
        return kept ? graphs_.TryAppend(graphs) : Move(kept);
    }

    bool IsDone() const noexcept {
        return stage_ == Stage::Done;
    }

    bool NeedsWork() const noexcept {
        return stage_ == Stage::Nodes && work_ && work_->NeedsWork() && !stopped_;
    }

    Span<const AssetId> UnsavedGraphs() const noexcept {
        return unsaved_.View();
    }

    usize CurrentItem() const noexcept {
        return stage_ == Stage::Nodes ? math::Min(current_, items_.Size()) : items_.Size();
    }

    void Work(PlantGraphRunner* runner) noexcept {
        if (auto done = work_->Work(runner != nullptr ? *runner : *runner_); !done) {
            stopped_ = done.Error();
        }
    }

    Result<void> Advance() noexcept {
        auto step = opened_.BeginStep();
        if (step) {
            step = stopped_ ? Result<void>::Failure(*stopped_) : RunStage();
        }

        if (!step) {
            return Abandon(Move(step));
        }

        step = opened_.EndStep();
        return step ? Move(step) : Abandon(Move(step));
    }

private:
    enum class Stage : uint8 {
        // 그래프마다 만들 것의 경로를 모은다.
        Plan,
        // 다음 그래프를 읽고 시트를 굽는다.
        Graph,
        // 그래프의 Export 노드들이다.
        Nodes,
        Done
    };

    Result<void> RunStage() noexcept {
        switch (stage_) {
        case Stage::Plan:
            return RunPlan();
        case Stage::Graph:
            return BeginGraph();
        case Stage::Nodes:
            return work_ ? RunNode() : BeginNode();
        case Stage::Done:
            break;
        }

        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 겹친 경로는 하나라도 쓰기 전에 찾는다.
    Result<void> RunPlan() noexcept {
        if (planned_ == 0) {
            if (auto made = nodes_.Initialize(); !made) {
                return made;
            }
        }

        if (planned_ < graphs_.Size()) {
            return Close(Plan(graphs_[planned_++]));
        }

        if (auto found = FindConflicts(); !found) {
            return found;
        }

        if (auto found = FindSharedMaterials(); !found) {
            return found;
        }

        LeaveOthers();
        end_ = first_;
        stage_ = end_ < items_.Size() ? Stage::Graph : Stage::Done;
        return Result<void>::Success();
    }

    bool IsChosen(const Guid& node) const noexcept {
        return chosen_.IsEmpty() || chosen_.Contains(node);
    }

    void LeaveOthers() noexcept {
        for (usize index = first_; index < items_.Size(); ++index) {
            PlantExportItem& item = items_[index];
            if (!item.IsBarkSheet() && item.node != Guid{} && !IsChosen(item.node)) {
                item.state = PlantExportState::NotChosen;
                item.problem.Clear();
            }
        }
    }

    // 그래프 하나의 노드들은 이어져 있다.
    Result<void> BeginGraph() noexcept {
        begin_ = end_;
        while (end_ < items_.Size() && items_[end_].graph == items_[begin_].graph) {
            ++end_;
        }

        if (items_[begin_].node == Guid{}) {
            NextGraph();
            return Result<void>::Success();
        }

        const AssetId id = items_[begin_].graph;
        auto content = UniquePtr<GraphContent>::TryMake(allocator_, allocator_);
        auto updates = UniquePtr<RecordUpdates>::TryMake(allocator_, allocator_);
        auto runner = UniquePtr<PlantGraphRunner>::TryMake(allocator_, allocator_);
        if (!content || !updates || !runner) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto read = Read(id, *content.Value()); !read) {
            if (read.Error() == ErrorCode::OutOfMemory) {
                return read;
            }

            NextGraph();
            return Close(
                SetReadProblem(items_[begin_], content.Value()->problems.View(), read.Error()));
        }

        content_ = Move(content.Value());
        updates_ = Move(updates.Value());
        runner_ = Move(runner.Value());
        node_ = 0;
        current_ = begin_;
        stage_ = Stage::Nodes;
        return BakeSheets(*content_, begin_, end_, *updates_);
    }

    // 다음에 내보낼 노드를 시작한다. 없으면 그래프를 마친다.
    Result<void> BeginNode() noexcept {
        while (node_ < content_->exports.Size()) {
            const PlantExportNode& node = content_->exports[node_];
            ++node_;
            PlantExportItem* const item = ItemOf(node.node, begin_, end_);
            if (item == nullptr || !item->problem.IsEmpty() || !IsChosen(node.node)) {
                continue;
            }

            // 그래프는 기록할 때까지 열어 둔다.
            auto mark = opened_.Mark();
            if (!mark) {
                return Result<void>::Failure(mark.Error());
            }

            nodeMark_ = mark.Value();
            current_ = static_cast<usize>(item - items_.Data());
            const PlantNodeExport::Settings settings{
                .service = service_,
                .lock = lock_,
                .options = options_,
                .nodes = nodes_,
                .document = content_->resolved.Document(),
                .node = node,
                .record = FindPlantRecord(content_->records, item->graph.value, node.node),
                .changed = changed_};
            auto work =
                UniquePtr<PlantNodeExport>::TryMake(allocator_, settings, *item, allocator_);
            if (!work) {
                return Result<void>::Failure(work.Error());
            }

            work_ = Move(work.Value());
            return Result<void>::Success();
        }

        return EndGraph();
    }

    Result<void> RunNode() noexcept {
        if (!work_->IsDone()) {
            if (auto step = work_->Advance(); !step) {
                return step;
            }
        }

        return work_->IsDone() ? EndNode() : Result<void>::Success();
    }

    Result<void> EndNode() noexcept {
        auto kept = KeepRecord();
        work_.Reset();
        auto closed = opened_.CloseFrom(nodeMark_);
        TellChanged();
        return kept ? Move(closed) : Move(kept);
    }

    // 이 일이 연 것을 닫은 뒤에도 열려 있으면 편집기의 다른 부분이 쓰는 것이다. 창이 새 값을 읽고,
    // 옛 편집을 되돌려 새 값을 덮지 않게 한다.
    void TellChanged() noexcept {
        EditorPackageCloseGuard* const guard = packages_.CloseGuard();
        for (const AssetId id : changed_) {
            if (guard != nullptr && packages_.Find(id) != nullptr && !opened_.Contains(id)) {
                guard->OnContentReplaced(id);
            }
        }

        changed_.Clear();
    }

    Result<void> KeepRecord() noexcept {
        if (!work_->HasRecord()) {
            return Result<void>::Success();
        }

        PlantExportRecord copy(allocator_);
        if (auto copied = CopyPlantRecord(work_->Record(), copy); !copied) {
            return copied;
        }

        return updates_->exports.TryPushBack(Move(copy));
    }

    Result<void> EndGraph() noexcept {
        auto recorded = options_.isCheck
                            ? Result<void>::Success()
                            : Record(items_[begin_].graph, *content_, *updates_, items_[begin_]);
        content_.Reset();
        updates_.Reset();
        runner_.Reset();
        NextGraph();
        return Close(Move(recorded));
    }

    void NextGraph() noexcept {
        stage_ = end_ < items_.Size() ? Stage::Graph : Stage::Done;
    }

    // 멈춰도 이미 쓴 것은 적는다.
    Result<void> Abandon(Result<void>&& step) noexcept {
        if (work_) {
            (void)EndNode();
        }

        if (content_) {
            (void)EndGraph();
        }

        stage_ = Stage::Done;
        return Close(Move(step));
    }

    Result<void> Close(Result<void>&& step) noexcept {
        auto closed = opened_.CloseFrom(0);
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
                                   : out.resolved.Build(nodes_, registry, packages_.Access(),
                                                        value.document, value.parameters.View(), {},
                                                        out.problems);
                });
            !read) {
            return read;
        }

        if (auto listed = ListPlantExports(nodes_, registry, packages_.Access(),
                                           out.resolved.Document(), out.exports);
            !listed) {
            return listed;
        }

        return ListSheets(out);
    }

    Result<void> ListSheets(GraphContent& out) noexcept {
        for (usize index = 0; index < out.exports.Size(); ++index) {
            Array<PlantBarkSheetNode> found(allocator_);
            if (auto listed =
                    ListPlantBarkSheets(nodes_, packages_.Registry(), packages_.Access(),
                                        out.resolved.Document(), out.exports[index].node, found);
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
                return SetReadProblem(*item.Value(), content.problems.View(), read.Error());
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

    PlantExportItem* ItemOf(const Guid& node, usize begin, usize end) noexcept {
        for (usize at = begin; at < end; ++at) {
            if (items_[at].node == node) {
                return &items_[at];
            }
        }

        return nullptr;
    }

    // 내보낼 node이고 메시를 쓸 자리가 있는지다. 연 것은 닫지 않는다. 오류: 할당 실패.
    Result<bool> HasPlace(AssetId graph, const GraphContent& content,
                          const PlantExportNode& node) noexcept {
        if (!IsChosen(node.node)) {
            return Result<bool>::Success(false);
        }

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
            .record = FindPlantRecord(content.records, graph.value, node.node),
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
        TellChanged();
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
                    .record = FindPlantRecord(content.sheetRecords, item->graph.value,
                                              content.sheets[at].node),
                    .changed = changed_};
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

    // records 가운데 문서에 남은 노드의 것이다.
    template <class Entry>
    Result<void> KeepKnown(const GraphContent& content, const Array<Entry>& records,
                           Array<Guid>& nodes) noexcept {
        for (const Entry& record : records) {
            bool isKnown = false;
            for (const nodegraph::Graph& graph : content.resolved.Document().graphs) {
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
                        PlantExportItem& item) noexcept {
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

        // 저장하지 않은 편집이 있으면 함께 저장하지 않는다.
        const bool wasClean = !packages_.Find(id)->HasUnsavedContent();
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

        if (step) {
            step = wasClean ? packages_.Save(id, *lock_, EditorSaveOptions{}, nullptr, nullptr)
                            : unsaved_.TryPushBack(id);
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
    PlantExportOptions options_;
    Array<PlantExportItem>& items_;
    Allocator& allocator_;
    usize first_;
    PlantGraphNodeRegistry nodes_;
    Array<AssetId> graphs_;
    // 비었으면 모두 내보낸다.
    Array<Guid> chosen_;
    Array<PlannedPath> paths_;
    Array<PlannedMaterial> materials_;
    PlantOpenedPackages opened_;
    // 이번에 값을 바꾼 에셋이다. 알리고 비운다.
    Array<AssetId> changed_;
    Array<AssetId> unsaved_;
    Stage stage_ = Stage::Plan;
    usize planned_ = 0;
    // 지금 그래프의 items_의 구간이다.
    usize begin_ = 0;
    usize end_ = 0;
    // 아래는 그래프 하나의 것이다.
    UniquePtr<GraphContent> content_;
    UniquePtr<RecordUpdates> updates_;
    UniquePtr<PlantGraphRunner> runner_;
    // 다음에 볼 Export 노드다.
    usize node_ = 0;
    usize nodeMark_ = 0;
    usize current_ = 0;
    UniquePtr<PlantNodeExport> work_;
    // Work가 실행을 멈출 오류로 끝났다.
    Optional<ErrorCode> stopped_;
};

PlantExportJob::PlantExportJob(AssetService& service, const AssetDatabaseLock* lock,
                               const PlantExportOptions& options,
                               Array<PlantExportItem>& items) noexcept
    : service_(service), lock_(lock), options_(options), items_(items) {
}

PlantExportJob::~PlantExportJob() noexcept = default;

Result<void> PlantExportJob::Start(Span<const AssetId> graphs, Span<const Guid> chosen) noexcept {
    if (state_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (lock_ == nullptr && !options_.isCheck) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto state =
        UniquePtr<State>::TryMake(items_.GetAllocator(), service_, lock_, options_, items_);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    if (auto started = state.Value()->Start(graphs, chosen); !started) {
        return started;
    }

    state_ = Move(state.Value());
    return Result<void>::Success();
}

bool PlantExportJob::IsDone() const noexcept {
    return !state_ || state_->IsDone();
}

bool PlantExportJob::NeedsWork() const noexcept {
    return state_ && state_->NeedsWork();
}

Result<void> PlantExportJob::Advance() noexcept {
    return IsDone() || NeedsWork() ? Result<void>::Failure(ErrorCode::NotReady) : state_->Advance();
}

void PlantExportJob::Work(PlantGraphRunner* runner) noexcept {
    if (NeedsWork()) {
        state_->Work(runner);
    }
}

Span<const AssetId> PlantExportJob::UnsavedGraphs() const noexcept {
    return state_ ? state_->UnsavedGraphs() : Span<const AssetId>();
}

usize PlantExportJob::CurrentItem() const noexcept {
    return state_ ? state_->CurrentItem() : items_.Size();
}

} // namespace rocks::plant
