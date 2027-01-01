#include <Prefab/PrefabGraphStage.h>
#include <Core/Diagnostics/Log.h>

// 원형 부분 그래프 함께 올리기다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E5).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabGraphStage{"Prefab"};

// 원형 노드 node(< 노드 수)를 담은 그래프 번호다(구간은 이어져 노드 전부를 덮는다 — E1).
usize GraphIndexOf(Span<const PrefabArchetypeGraph> graphs, uint32 node) noexcept {
    usize graph = 0;
    while (node >= graphs[graph].firstNode + graphs[graph].nodeCount) {
        ++graph;
    }

    return graph;
}

// 그 그래프의 객체 노드를 모두 표지했는지다. 선언 subobject 노드는 표지하지 않는 것이 규칙이다.
bool SkipsWholeGraph(const PrefabArchetype& archetype, const PrefabArchetypeGraph& graph,
                     Span<const uint8> skip) noexcept {
    if (skip.IsEmpty()) {
        return false;
    }

    for (uint32 node = graph.firstNode; node < graph.firstNode + graph.nodeCount; ++node) {
        if (skip[node] == 0 && !(archetype.NodeType(node).type == TypeId{})) {
            return false;
        }
    }

    return true;
}

} // namespace

PrefabGraphStage::PrefabGraphStage(Allocator& allocator) noexcept
    : allocator_(allocator), stages_(allocator), removedImports_(allocator), nodes_(allocator),
      imports_(allocator) {
}

Result<void> PrefabGraphStage::Begin(ObjectRegistry& registry, TypeRegistry& types,
                                     const ObjectAccessContext& access,
                                     const PrefabArchetype& archetype,
                                     const WorldBodyLoadOptions& load,
                                     Span<const uint8> skip) noexcept {
    if (begun_ || (!skip.IsEmpty() && skip.Size() != archetype.NodeCount())) {
        Log::Error(LogPrefabGraphStage,
                   "Prefab {Prefab} graph stage was begun twice or given a removal mask of {Mask} "
                   "bytes for {Nodes} nodes",
                   archetype.Asset().value, skip.Size(), archetype.NodeCount());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 실패해도 다시 쓰지 못한다(일부 그래프만 연 채로 Stage하지 않게 — archetype_은 성공 뒤에
    // 둔다).
    begun_ = true;
    const Span<const PrefabArchetypeGraph> graphs = archetype.Graphs();
    if (!stages_.TryReserve(graphs.Size()) || !removedImports_.TryReserve(graphs.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PrefabArchetypeGraph& graph : graphs) {
        if (SkipsWholeGraph(archetype, graph, skip)) {
            (void)stages_.TryPushBack(UniquePtr<WorldBodyStage>());
            continue;
        }

        const WorldBodyTables tables{graph.types.View(), graph.subobjects.View()};
        WorldBodyTableCheck again(allocator_);
        if (judgeAgain_) {
            WorldBodyTableOptions check;
            check.configuration = load.configuration;
            check.label = load.label;
            check.diagnostic = load.diagnostic;
            if (auto judged = CheckWorldBodyTables(allocator_, types, tables, check, again);
                !judged) {
                return judged;
            }
        }

        WorldBodyLoadOptions options = load;
        options.judged = judgeAgain_ ? &again : &graph.judged;
        options.importTypes = graph.importTypes.View();
        options.afterApply = nullptr;
        options.afterApplyUser = nullptr;
        options.droppedReference = dropped_ != nullptr ? &NoteDropped : nullptr;
        options.droppedReferenceUser = this;
        options.skipNodes =
            skip.IsEmpty() ? Span<const uint8>() : skip.Slice(graph.firstNode, graph.nodeCount);
        auto begun =
            BeginWorldBody(allocator_, registry, types, access, graph.body.View(), tables, options);
        if (!begun) {
            return Result<void>::Failure(begun.Error());
        }

        if (auto valid = ValidateWorldBody(*begun.Value()); !valid) {
            return valid;
        }

        (void)stages_.TryPushBack(Move(begun.Value()));
    }

    // 삭제 노드를 가리키는 import 표지다(삭제 참조 진단이 import 출현을 센다). 모든 그래프를 연 뒤
    // 대상 그래프 요약의 removed로 본다: graph는 표지 노드의 Outer 자손(선언 subobject 포함)도
    // 지우고, Outer는 늘 같은 그래프라 그 요약이 자손 삭제까지 담는다(16.38.1절 E5).
    for (const PrefabArchetypeGraph& graph : graphs) {
        Array<uint8> removed(allocator_);
        bool any = false;
        if (!skip.IsEmpty() && !graph.imports.IsEmpty()) {
            if (!removed.TryResize(graph.imports.Size())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            for (usize slot = 0; slot < graph.imports.Size(); ++slot) {
                const uint32 target = graph.imports[slot];
                if (target == PrefabGraphImportNone) {
                    continue;
                }

                const usize owner = GraphIndexOf(graphs, target);
                if (!stages_[owner]) {
                    removed[slot] = 1;
                    any = true;
                    continue;
                }

                auto summary = stages_[owner]->NodeSummary(target - graphs[owner].firstNode);
                if (!summary) {
                    return Result<void>::Failure(summary.Error());
                }

                removed[slot] = summary.Value().removed ? 1 : 0;
                any = any || removed[slot] != 0;
            }
        }

        if (!any) {
            removed.Clear();
        }

        (void)removedImports_.TryPushBack(Move(removed));
    }

    archetype_ = &archetype;
    return Result<void>::Success();
}

Result<Span<const ObjectHandle>> PrefabGraphStage::Stage(ConstructionContext& transaction,
                                                         PrefabGraphAfterFields after,
                                                         void* user) noexcept {
    using Out = Result<Span<const ObjectHandle>>;
    auto fail = [&](ErrorCode error) noexcept {
        (void)transaction.Fail(error);
        return Out::Failure(error);
    };
    if (archetype_ == nullptr || staged_) {
        return fail(ErrorCode::InvalidArgument);
    }

    staged_ = true;
    if (!nodes_.TryReserve(archetype_->NodeCount())) {
        return fail(ErrorCode::OutOfMemory);
    }

    // 1. 모든 그래프의 객체를 먼저 만든다(import가 앞·뒤 그래프 어디든 가리킬 수 있다).
    for (usize graph = 0; graph < stages_.Size(); ++graph) {
        if (!stages_[graph]) {
            for (uint32 node = 0; node < archetype_->Graphs()[graph].nodeCount; ++node) {
                // 용량은 위에서 확보했다.
                (void)nodes_.TryPushBack(ObjectHandle{});
            }

            continue;
        }

        auto created = CreateWorldBodyObjects(*stages_[graph], transaction);
        if (!created) {
            return Out::Failure(created.Error());
        }

        if (!nodes_.TryAppend(created.Value())) {
            return fail(ErrorCode::OutOfMemory);
        }
    }

    // 2. 그래프마다 필드를 적용한다. import i는 원형 노드 imports[i]의 handle이다(없거나 삭제
    // 노드면 null — 미해결 import는 그 값이 null).
    const Span<const PrefabArchetypeGraph> graphs = archetype_->Graphs();
    for (usize graph = 0; graph < stages_.Size(); ++graph) {
        if (!stages_[graph]) {
            continue;
        }

        const Span<const uint32> targets = graphs[graph].imports.View();
        imports_.Clear();
        if (!imports_.TryReserve(targets.Size())) {
            return fail(ErrorCode::OutOfMemory);
        }

        for (const uint32 target : targets) {
            (void)imports_.TryPushBack(target == PrefabGraphImportNone ? ObjectHandle{}
                                                                       : nodes_[target]);
        }

        graph_ = graph;
        if (auto applied = ApplyWorldBodyFields(*stages_[graph], transaction, imports_.View());
            !applied) {
            return Out::Failure(applied.Error());
        }
    }

    // 3. 호출자 콜백(override 적용)은 모든 그래프 적용 뒤 한 번이다.
    if (after != nullptr) {
        if (auto applied = after(transaction, nodes_.View(), user); !applied) {
            return fail(applied.Error());
        }
    }

    // 4. Required 실효 값(필드 → override → Required — StageWorldBodyObjects + afterApply 순서).
    for (graph_ = 0; graph_ < stages_.Size(); ++graph_) {
        if (!stages_[graph_]) {
            continue;
        }

        if (auto checked = CheckWorldBodyRequired(*stages_[graph_], transaction); !checked) {
            return Out::Failure(checked.Error());
        }
    }

    return Out::Success(nodes_.View());
}

Result<void> PrefabGraphStage::NoteDropped(const GraphDroppedReference& dropped,
                                           void* user) noexcept {
    auto& self = *static_cast<PrefabGraphStage*>(user);
    const PrefabArchetypeGraph& graph = self.archetype_->Graphs()[self.graph_];
    const uint32 target =
        dropped.external ? graph.imports[dropped.target - 1] : graph.firstNode + dropped.target;
    if (target == PrefabGraphImportNone) {
        return Result<void>::Success();
    }

    return self.dropped_->Add(
        {.node = graph.firstNode + dropped.objectIndex, .target = target, .weak = dropped.weak},
        dropped.path);
}

bool PrefabGraphStage::LeftEmpty(const FieldDiagnostic& diagnostic) const noexcept {
    if (dropped_ == nullptr || archetype_ == nullptr || graph_ >= archetype_->Graphs().Size()) {
        return false;
    }

    return dropped_->Contains(archetype_->Graphs()[graph_].firstNode + diagnostic.objectIndex,
                              diagnostic.path);
}

Result<void> PrefabGraphStage::Finish() noexcept {
    for (const UniquePtr<WorldBodyStage>& stage : stages_) {
        if (!stage) {
            continue;
        }

        if (auto bound = FinishWorldBodyCommit(*stage); !bound) {
            return bound;
        }
    }

    return Result<void>::Success();
}

usize PrefabGraphStage::GraphCount() const noexcept {
    usize count = 0;
    for (const UniquePtr<WorldBodyStage>& stage : stages_) {
        count += stage ? 1u : 0u;
    }

    return count;
}

Result<uint32> PrefabGraphStage::RemovedReferences(uint32 node) const noexcept {
    if (archetype_ == nullptr || node >= archetype_->NodeCount()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const PrefabArchetypeGraph> graphs = archetype_->Graphs();
    const usize graph = GraphIndexOf(graphs, node);
    if (!stages_[graph]) {
        return Result<uint32>::Success(0u);
    }

    const usize local = node - graphs[graph].firstNode;
    auto summary = stages_[graph]->NodeSummary(local);
    if (!summary) {
        return Result<uint32>::Failure(summary.Error());
    }

    uint32 count = summary.Value().removedReferences;
    if (!removedImports_[graph].IsEmpty()) {
        auto imported =
            CountWorldBodyImportReferences(*stages_[graph], local, removedImports_[graph].View());
        if (!imported) {
            return imported;
        }

        count += imported.Value();
    }

    return Result<uint32>::Success(count);
}

} // namespace rocks
