#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphEditorNodes.h"

#include "../EditorAnimationLog.h"
#include "AnimationGraphVisuals.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <GraphView/GraphVisualRegistry.h>
#include <Platform/Fatal.h>

namespace rocks::editor {

void AnimationDocumentNodesDeleter::operator()(
    AnimationDocumentNodeRegistry* nodes) const noexcept {
    DestroyAt(nodes);
    if (!allocator->Deallocate(nodes)) {
        platform::Fatal("The animation graph node registry storage could not be released");
    }
}

AnimationGraphEditorNodes::AnimationGraphEditorNodes(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

AnimationGraphEditorNodes::~AnimationGraphEditorNodes() noexcept = default;

AnimationDocumentNodeRegistry& AnimationGraphEditorNodes::Documents() const noexcept {
    ROCKS_ASSERT(documents_);
    return *documents_;
}

Result<void> AnimationGraphEditorNodes::Prepare(NamePool* names, GraphEditing* graphs) noexcept {
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (documents_ && &documents_->Names() != names) {
        Release(graphs);
    }

    if (!documents_) {
        if (auto made = MakeDocuments(*names); !made) {
            return made;
        }
    }

    if (auto updated = documents_->Update(); !updated) {
        Log::Error(LogEditorAnimation,
                   "The animation graph node types could not be registered ({Error})",
                   ErrorCodeName(updated.Error()));
        return updated;
    }

    const uint64 revision = documents_->Catalog().Nodes().Revision();
    if (visuals_ && visualsRevision_ == revision) {
        return Result<void>::Success();
    }

    auto visuals = MakeAnimationGraphVisuals(allocator_, documents_->Catalog());
    if (!visuals) {
        return Result<void>::Failure(visuals.Error());
    }

    visuals_ = Move(visuals.Value());
    visualsRevision_ = revision;
    return Result<void>::Success();
}

Result<void> AnimationGraphEditorNodes::MakeDocuments(NamePool& names) noexcept {
    auto storage = allocator_.Allocate(sizeof(AnimationDocumentNodeRegistry),
                                       alignof(AnimationDocumentNodeRegistry));
    if (!storage) {
        return Result<void>::Failure(storage.Error());
    }

    documents_ = UniquePtr<AnimationDocumentNodeRegistry, AnimationDocumentNodesDeleter>(
        InitializeAt<AnimationDocumentNodeRegistry>(storage.Value(), allocator_, names,
                                                    EngineAnimationNodes()),
        AnimationDocumentNodesDeleter{&allocator_});
    return Result<void>::Success();
}

void AnimationGraphEditorNodes::Release(GraphEditing* graphs) noexcept {
    // 창을 닫아도 그래프 세션은 남아 등록부를 가리킨다. 셸이 끝났으면 세션도 이미 없다.
    if (documents_ && graphs != nullptr) {
        if (auto closed = graphs->CloseSessions(documents_->Registry()); !closed) {
            Log::Error(LogEditorAnimation,
                       "The animation graph sessions could not be closed ({Error}); the node "
                       "registry is kept",
                       ErrorCodeName(closed.Error()));
            // 의도한 누수다. 세션이 가리키는 등록부를 부수지 않는다.
            (void)documents_.Release();
        }
    }

    documents_.Reset();
    visuals_.Reset();
    visualsRevision_ = 0;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
