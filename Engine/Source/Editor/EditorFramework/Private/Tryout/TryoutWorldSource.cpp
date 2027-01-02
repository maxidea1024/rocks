#include "TryoutWorldSource.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/ActorFolderTree.h>
#include <EditorBackend/WorldEditing/ActorFolders.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>

// 도는 게임의 World를 에디터 패널에 보이는 소스다(Docs/Design/RocksStrata 54.3절).
namespace rocks::editor {

TryoutWorldSource::TryoutWorldSource(Allocator& allocator, EditDocumentGate& session,
                                     EditorWorldSource* edited) noexcept
    : EditorWorldSource(allocator), allocator_(allocator), session_(session), edited_(edited),
      documents_(allocator), commands_(allocator, documents_), structure_(allocator, documents_),
      unnamed_(allocator) {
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
        NameActors();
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
        } else {
            NameActors();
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
    nameAll_ = true;
    foldersCopied_ = false;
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
    unnamed_.Clear();
    nameAll_ = false;
}

void TryoutWorldSource::NameActors() noexcept {
    World* const edit = edited_ != nullptr ? edited_->GetWorld() : nullptr;
    if (edit != nullptr && (nameAll_ || !unnamed_.IsEmpty())) {
        Result<void> named = Result<void>::Success();
        const auto name = [&](ObjectHandle actor) noexcept {
            if (auto done = NameActor(*edit, actor); !done && named) {
                named = Move(done);
            }
        };
        naming_ = true;
        if (nameAll_) {
            world_->ForEachActor(name);
        } else {
            for (const ObjectHandle actor : unnamed_) {
                name(actor);
            }
        }

        naming_ = false;
        if (!named) {
            Log::Warning(LogEditorFramework,
                         "Some actors of the Tryout World are shown without their editor names "
                         "({Error})",
                         ErrorCodeName(named.Error()));
        }
    }

    unnamed_.Clear();
    nameAll_ = false;
}

Result<void> TryoutWorldSource::NameActor(World& edit, ObjectHandle actor) noexcept {
    const Guid entity = world_->HasActor(actor) && !world_->IsPendingDestroy(actor)
                            ? world_->GetEntityId(actor)
                            : Guid{};
    const ObjectHandle counterpart =
        entity == Guid{} ? ObjectHandle{} : edit.FindActorByEntityId(entity);
    if (counterpart.IsNull()) {
        return Result<void>::Success();
    }

    if (!foldersCopied_) {
        // 짝이 하나라도 있어야 편집하던 레벨이다(게임이 옮겨 간 다른 맵에는 넣지 않는다).
        foldersCopied_ = true;
        if (auto copied = CopyFolders(edit); !copied) {
            return copied;
        }
    }

    auto borrowed = edit.Resolve<Actor>(counterpart);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto source = borrowed.Value().Get();
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    const StringView label = source.Value()->Label();
    const Guid folder = ActorFolders::FolderOf(edit, counterpart);
    return world_->With<Actor>(actor, [&](Actor& value) noexcept {
        if (value.FolderId() == Guid{}) {
            value.SetFolderId(folder);
        }

        return value.Label().IsEmpty() ? value.SetLabel(label) : Result<void>::Success();
    });
}

Result<void> TryoutWorldSource::CopyFolders(World& edit) noexcept {
    ActorFolderTree tree(allocator_);
    if (auto read = tree.Read(edit, edited_->Level()); !read) {
        return read;
    }

    return world_->With<rocks::Level>(Level(), [&tree](rocks::Level& level) noexcept {
        for (const LevelFolder& folder : tree.Folders()) {
            if (level.FindFolder(folder.id) != nullptr) {
                continue;
            }

            if (auto added = level.AddFolder(folder.id, folder.label.View(), folder.parent);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    });
}

void TryoutWorldSource::OnActor(void* context, World&, const ActorNotice& notice) noexcept {
    auto& self = *static_cast<TryoutWorldSource*>(context);
    switch (notice.kind) {
    case ActorNoticeKind::Starting:
        self.structureChanged_ = true;
        // 편집 World는 게임 프레임 안에서 읽지 못한다. 프레임 밖(Follow)에서 옮긴다.
        if (self.edited_ != nullptr && !self.nameAll_ && !self.unnamed_.TryPushBack(notice.actor)) {
            self.nameAll_ = true;
        }

        return;
    case ActorNoticeKind::Ending:
    case ActorNoticeKind::ComponentAdded:
    case ActorNoticeKind::ComponentRemoving:
    case ActorNoticeKind::AttachmentChanged:
        self.structureChanged_ = true;
        return;
    case ActorNoticeKind::LabelChanged:
        self.structureChanged_ = self.structureChanged_ || !self.naming_;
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
