#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphChecker.h"

#include "../EditorAnimationLog.h"
#include "AnimationGraphSignatures.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphAssetCompiler.h>
#include <AnimationGraphTools/AnimationGraphReferences.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/AppliedAssetReader.h>
#include <GraphView/GraphSessionModel.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace animation_graph_checker {

using Severity = nodegraph::GraphDiagnosticSeverity;

void Add(ContentHasher& hasher, uint64 value) noexcept {
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value)));
}

void Add(ContentHasher& hasher, ObjectHandle object) noexcept {
    Add(hasher, object.registry);
    Add(hasher, (static_cast<uint64>(object.slot) << 32) | object.generation);
}

// 수를 먼저 넣어 배열 사이의 경계를 가린다.
void Add(ContentHasher& hasher, Span<const ObjectHandle> objects) noexcept {
    Add(hasher, static_cast<uint64>(objects.Size()));
    for (const ObjectHandle object : objects) {
        Add(hasher, object);
    }
}

bool HasError(const nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
        if (item.severity == Severity::Error) {
            return true;
        }
    }

    return false;
}

} // namespace animation_graph_checker

AnimationGraphChecker::AnimationGraphChecker(Allocator& allocator) noexcept
    : allocator_(allocator), map_(allocator), shown_(allocator), seen_(allocator) {
}

AnimationGraphChecker::~AnimationGraphChecker() noexcept {
    Stop();
}

Result<void> AnimationGraphChecker::Start(const AnimationGraphCheckerArgs& args) noexcept {
    if (args.packages == nullptr || args.nodes == nullptr || args.signatures == nullptr ||
        args.document == nullptr || !args.model || args.asset.IsNull() || args.object.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = args;
    started_ = true;
    checked_ = false;
    return Result<void>::Success();
}

void AnimationGraphChecker::Stop() noexcept {
    args_ = {};
    seen_.Clear();
    started_ = false;
}

bool AnimationGraphChecker::IsDragging() const noexcept {
    return started_ &&
           (args_.model->InteractionOwner() != nullptr || args_.document->OpenDrags() != 0);
}

bool AnimationGraphChecker::IsClosed() const noexcept {
    return !started_ || args_.model->IsClosed();
}

bool AnimationGraphChecker::IsCurrent() const noexcept {
    return !IsClosed() && !HasChanges();
}

bool AnimationGraphChecker::NeedsUpdate() const noexcept {
    return !IsClosed() && !IsDragging() && HasChanges();
}

void AnimationGraphChecker::Update() noexcept {
    if (NeedsUpdate()) {
        Run();
    }
}

AnimationGraphCheckState AnimationGraphChecker::CheckNow() noexcept {
    if (IsClosed()) {
        // 앞의 결과가 지금 문서의 것인지 알 수 없다.
        state_ = AnimationGraphCheckState::Unknown;
        error_ = ErrorCode::NotReady;
        return state_;
    }

    Run();
    return state_;
}

uint64 AnimationGraphChecker::Generation() const noexcept {
    const EditorPackageInfo* const package = args_.packages->Find(args_.asset);
    return package != nullptr ? package->generation : 0;
}

uint64 AnimationGraphChecker::IndexRevision() const noexcept {
    const AssetIndex* const index = args_.packages->Index();
    return index != nullptr ? index->Revision() : 0;
}

AnimationGraphChecker::Seen AnimationGraphChecker::Look(AssetId asset) const noexcept {
    return {.stamp = args_.applied != nullptr ? args_.applied->StampApplied(asset)
                                              : StampEditorPackage(*args_.packages, asset),
            .signature = args_.signatures->RevisionOf(asset)};
}

bool AnimationGraphChecker::HasChanges() const noexcept {
    if (!checked_ || Generation() != generation_ || IndexRevision() != indexRevision_) {
        return true;
    }

    for (const Seen& seen : seen_) {
        const Seen now = Look(seen.stamp.id);
        if (now.signature != seen.signature || !SameEditorPackageContent(seen.stamp, now.stamp)) {
            return true;
        }
    }

    return false;
}

void AnimationGraphChecker::Run() noexcept {
    // 실패해도 본 것으로 적는다. 프레임마다 같은 실패를 되풀이하지 않는다. 다음 변경이 다시 건다.
    checked_ = true;
    generation_ = Generation();
    ++checks_;
    AssetId failed = args_.asset;
    nodegraph::GraphDiagnosticList diagnostics(allocator_);
    Result<void> run = Check(diagnostics, failed);
    // 배열을 맞추며 패키지를 연 뒤의 상태를 적는다. 여는 동안 색인이 바뀔 수 있다.
    indexRevision_ = IndexRevision();
    const Result<void> seen = SeeReferences();
    if (run) {
        run = seen ? Keep(diagnostics) : Result<void>::Failure(seen.Error());
    }

    if (run) {
        error_ = ErrorCode::None;
        return;
    }

    state_ = AnimationGraphCheckState::Unknown;
    error_ = run.Error();
    map_.Clear();
    Log::Warning(LogEditorAnimation,
                 "The animation graph {Asset} could not be checked: {Failed} failed ({Error})",
                 args_.asset, failed, ErrorCodeName(run.Error()));
}

Result<void> AnimationGraphChecker::Check(nodegraph::GraphDiagnosticList& diagnostics,
                                          AssetId& failed) noexcept {
    EditorPackageSet& packages = *args_.packages;
    uint64 opens = 0;
    EditorDependencyOpener opener(packages, opens);
    AssetDiagnostic failure;
    bool changed = false;
    if (auto synced = SyncAnimationGraphReferences({.registry = &packages.Registry(),
                                                    .access = packages.Access(),
                                                    .opener = &opener,
                                                    .catalog = &args_.nodes->Catalog(),
                                                    .nodes = &args_.nodes->Registry(),
                                                    .failure = &failure},
                                                   args_.object, changed);
        !synced) {
        failed = failure.asset.IsNull() ? args_.asset : failure.asset;
        return synced;
    }

    auto compiled = UpdateAnimationGraphProgram(
        packages.Registry(), packages.Access(), args_.object, *args_.nodes, allocator_, diagnostics,
        {.appliedSignatures = args_.signatures->View(*args_.nodes), .sourceMap = &map_});
    if (!compiled) {
        return animation_graph_checker::HasError(diagnostics) ? Result<void>::Success()
                                                              : Move(compiled);
    }

    return ReadContent();
}

Result<void> AnimationGraphChecker::SeeReferences() noexcept {
    seen_.Clear();
    Array<AnimationReference> references(allocator_);
    // 알 수 없는 노드의 에셋은 볼 수 없다. 그 노드는 컴파일이 진단한다.
    bool complete = false;
    if (auto read = ReadObject<AnimationGraph>(
            args_.packages->Registry(), args_.packages->Access(), args_.object,
            [&](const AnimationGraph& graph) noexcept {
                return CollectAnimationGraphReferences(graph.document, args_.nodes->Catalog(),
                                                       args_.nodes->Registry(), allocator_,
                                                       references, complete);
            });
        !read) {
        return read;
    }

    for (const AnimationReference& reference : references) {
        // 자기를 다시 부르는 그래프면 편집 세대가 이미 본다.
        const AssetId asset{reference.asset};
        if (asset == args_.asset) {
            continue;
        }

        if (auto added = seen_.TryPushBack(Look(asset)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphChecker::ReadContent() noexcept {
    return ReadObject<AnimationGraph>(
        args_.packages->Registry(), args_.packages->Access(), args_.object,
        [&](const AnimationGraph& graph) noexcept {
            using animation_graph_checker::Add;
            ContentHasher hasher;
            hasher.Update(Span<const uint8>(map_.program.bytes, ContentHash::Bytes));
            Add(hasher, graph.clips.View());
            Add(hasher, graph.blends.View());
            Add(hasher, graph.curves.View());
            Add(hasher, graph.graphs.View());
            Add(hasher, graph.skeleton.Handle());
            content_ = hasher.Finish();
            return Result<void>::Success();
        });
}

Result<void> AnimationGraphChecker::Keep(nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    using animation_graph_checker::Severity;
    nodegraph::GraphDiagnosticList shown(allocator_);
    usize errors = 0;
    const Severity order[] = {Severity::Error, Severity::Warning};
    for (const Severity severity : order) {
        for (nodegraph::GraphDiagnostic& item : diagnostics.items) {
            if (item.severity != severity) {
                continue;
            }

            if (auto added = shown.items.TryPushBack(Move(item)); !added) {
                return added;
            }
        }

        errors = severity == Severity::Error ? shown.items.Size() : errors;
    }

    state_ = errors != 0              ? AnimationGraphCheckState::Errors
             : !shown.items.IsEmpty() ? AnimationGraphCheckState::Warnings
                                      : AnimationGraphCheckState::Valid;
    errors_ = errors;
    if (!nodegraph::SameGraphDiagnostics(shown, shown_)) {
        shown_ = Move(shown);
        ++diagnosticsRevision_;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
