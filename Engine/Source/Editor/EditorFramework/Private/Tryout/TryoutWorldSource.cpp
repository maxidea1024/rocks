#include "TryoutWorldSource.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <World/World.h>

// 도는 게임의 World를 에디터 패널에 보이는 소스다(Docs/Design/RocksStrata 54.3절).
namespace rocks::editor {

TryoutWorldSource::TryoutWorldSource(Allocator& allocator, EditDocumentGate& session) noexcept
    : EditorWorldSource(allocator), allocator_(allocator), session_(session), documents_(allocator),
      commands_(allocator, documents_), structure_(allocator, documents_) {
}

TryoutWorldSource::~TryoutWorldSource() {
    releasing_ = true;
    CloseDocument();
}

ObjectHandle TryoutWorldSource::Level() const noexcept {
    if (world_ == nullptr) {
        return {};
    }

    const ObjectHandle main = world_->MainLevel();
    return main.IsNull() ? world_->PersistentLevel() : main;
}

TypeRegistry* TryoutWorldSource::Types() const noexcept {
    return world_ != nullptr ? &world_->Objects().Types() : nullptr;
}

void TryoutWorldSource::Follow(World* world) noexcept {
    const ContextId context = world != nullptr ? world->Access().context : ContextId{};
    if (document_ && world == world_ && context == context_) {
        (void)document_->Selection().Prune();
        const bool structureChanged = structureChanged_;
        structureChanged_ = false;
        NotifyWorldAdvanced(structureChanged);
        return;
    }

    if (document_) {
        Release(*world_);
    }

    if (world != nullptr && context != skipped_) {
        if (auto opened = Open(*world); !opened) {
            skipped_ = context;
            Log::Error(LogEditorFramework,
                       "The Tryout World '{World}' cannot be shown in the editor panels ({Error})",
                       world->Name(), ErrorCodeName(opened.Error()));
        }
    }

    if (changePending_) {
        changePending_ = false;
        ++generation_;
        NotifyWorldChanged();
    }
}

void TryoutWorldSource::Release(World& world) noexcept {
    const ContextId context = world.Access().context;
    // 끝나는 World를 파괴가 밀리는 동안 다시 열지 않는다.
    skipped_ = context;
    if (!document_ || &world != world_ || context != context_) {
        return;
    }

    releasing_ = true;
    NotifyWorldReleasing();
    if (auto canceled = commands_.CancelDocumentDrags(document_->Id()); !canceled) {
        Log::Warning(LogEditorFramework,
                     "Open drags on the ending Tryout World could not be cancelled ({Error})",
                     ErrorCodeName(canceled.Error()));
    }

    CloseDocument();
    releasing_ = false;
    changePending_ = true;
}

Result<void> TryoutWorldSource::Open(World& world) noexcept {
    auto made = UniquePtr<WorldDocument>::TryMake(allocator_, allocator_, world);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->SetGate(this);
    if (auto started = made.Value()->Start(); !started) {
        return started;
    }

    if (auto registered = documents_.Register(*made.Value()); !registered) {
        return Result<void>::Failure(registered.Error());
    }

    if (auto observed = world.AddActorObserver(&TryoutWorldSource::OnActor, this); !observed) {
        documents_.Unregister(*made.Value());
        return observed;
    }

    document_ = Move(made.Value());
    world_ = &world;
    context_ = world.Access().context;
    structureChanged_ = false;
    changePending_ = true;
    return Result<void>::Success();
}

void TryoutWorldSource::CloseDocument() noexcept {
    if (!document_) {
        return;
    }

    if (auto removed = world_->RemoveActorObserver(&TryoutWorldSource::OnActor, this); !removed) {
        Log::Warning(LogEditorFramework, "The Tryout World observer was already gone ({Error})",
                     ErrorCodeName(removed.Error()));
    }

    documents_.Unregister(*document_);
    document_.Reset();
    world_ = nullptr;
    context_ = {};
}

void TryoutWorldSource::OnActor(void* context, World&, const ActorNotice& notice) noexcept {
    switch (notice.kind) {
    case ActorNoticeKind::Starting:
    case ActorNoticeKind::Ending:
    case ActorNoticeKind::ComponentAdded:
    case ActorNoticeKind::ComponentRemoving:
    case ActorNoticeKind::AttachmentChanged:
        static_cast<TryoutWorldSource*>(context)->structureChanged_ = true;
        return;
    default:
        return;
    }
}

Result<void> TryoutWorldSource::Enter() noexcept {
    return releasing_ ? Result<void>::Success() : session_.Enter();
}

void TryoutWorldSource::Leave() noexcept {
    if (!releasing_) {
        session_.Leave();
    }
}

} // namespace rocks::editor
