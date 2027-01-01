#include "AgentChanges.h"

#include "AgentObjectText.h"

#include <Core/Move.h>
#include <EditorBackend/WorldEditing/ActorListing.h>
#include <Object/PropertyPath.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>

namespace rocks::editor {

namespace {

// 같은 편집이 이어지는지 볼 뒤쪽 기록 수다(끌기는 프레임마다 같은 편집을 알린다).
constexpr usize MergeWindow = 32;
// 한 번의 편집에서 적을 객체 수다. 넘으면 전체를 다시 읽는 편이 짧다.
constexpr usize MaxObjectsPerEdit = 64;

// 되돌리기가 무엇을 바꿨는지는 필드로 알 수 없다.
constexpr StringView UndoneText = "(undo)";

// 필드 경로를 두 단계까지만 남긴다. 위치를 끌면 x·y·z가 따로 오지만 한 줄이면 된다.
StringView ShortPath(StringView path) noexcept {
    usize dots = 0;
    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (path.Data()[index] == '.' && ++dots == 2) {
            return StringView(path.Data(), index);
        }
    }

    return path;
}

} // namespace

AgentChanges::AgentChanges(Allocator& allocator, AgentObjectIds& ids) noexcept
    : allocator_(allocator), ids_(ids), changes_(allocator), known_(allocator) {
}

AgentChanges::~AgentChanges() noexcept {
    Detach();
}

void AgentChanges::Attach(World& world) noexcept {
    Detach();
    world_ = &world;
    if (EditObservers* observers = world.Objects().GetEditObservers()) {
        // 자리를 얻지 못하면 값 편집을 듣지 못한다. 생기고 사라진 것은 목록 비교로 알린다.
        static_cast<void>(observers->Add(*this));
    }

    Sync(0);
    // 처음 본 Actor는 바뀐 것이 아니다.
    changes_.Clear();
    oldest_ = next_;
}

void AgentChanges::Detach() noexcept {
    if (world_ != nullptr) {
        if (EditObservers* observers = world_->Objects().GetEditObservers()) {
            observers->Remove(*this);
        }
    }

    world_ = nullptr;
    known_.Clear();
    Lose();
}

void AgentChanges::Lose() noexcept {
    changes_.Clear();
    // 이미 준 순번으로 물으면 빠진 것이 있다고 답하게 한다.
    ++next_;
    oldest_ = next_;
}

bool AgentChanges::Covers(uint64 cursor) const noexcept {
    return cursor < next_ && cursor + 1 >= oldest_;
}

void AgentChanges::Add(Kind kind, uint32 actor, uint32 part, StringView text) noexcept {
    const usize count = changes_.Size();
    const usize window = count < MergeWindow ? count : MergeWindow;
    for (usize back = 1; back <= window; ++back) {
        const usize index = count - back;
        Change& known = changes_[index];
        if (known.kind != kind || known.actor != actor || known.part != part ||
            known.source != source_ || known.text.View() != text) {
            continue;
        }

        // 이미 읽은 쪽도 다시 보도록 새 순번으로 맨 뒤에 옮긴다.
        Change moved = Move(known);
        static_cast<void>(changes_.TryRemoveAt(index));
        moved.sequence = next_++;
        // 방금 하나를 빼서 자리가 있다.
        static_cast<void>(changes_.TryPushBack(Move(moved)));
        return;
    }

    if (count == Capacity) {
        oldest_ = changes_[0].sequence + 1;
        static_cast<void>(changes_.TryRemoveAt(0));
    }

    Change change(allocator_);
    change.sequence = next_;
    change.source = source_;
    change.kind = kind;
    change.actor = actor;
    change.part = part;
    if (!change.text.TryAssign(text) || !changes_.TryPushBack(Move(change))) {
        Lose();
        return;
    }

    ++next_;
}

void AgentChanges::Sync(uint64 revision) noexcept {
    if (world_ == nullptr || (pass_ != 0 && revision != 0 && revision == revision_)) {
        return;
    }

    revision_ = revision;
    ++pass_;
    World& world = *world_;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        const auto listed = IsListedInEditor(world, actor);
        if (!listed || !listed.Value()) {
            return;
        }

        const uint32 id = AgentActorId(world, ids_, actor);
        if (KnownActor* known = known_.Find(id)) {
            known->seen = pass_;
            return;
        }

        StringBuilder<256> text(allocator_);
        WriteAgentName(world, actor, text);
        KnownActor added(allocator_);
        added.seen = pass_;
        if (id == 0 || text.HasFailed() || !added.text.TryAssign(text.View()) ||
            !known_.Insert(id, Move(added))) {
            Lose();
            return;
        }

        Add(Kind::Added, id, 0, text.View());
    });

    const uint64 pass = pass_;
    const auto erased = known_.EraseIf([&](const uint32& id, const KnownActor& known) noexcept {
        if (known.seen == pass) {
            return false;
        }

        Add(Kind::Removed, id, 0, known.text.View());
        return true;
    });
    if (!erased) {
        Lose();
    }
}

void AgentChanges::AddEdit(ObjectHandle object, StringView text) noexcept {
    World& world = *world_;
    ObjectHandle actor = object;
    const auto owner = world.With<Component>(
        object, [](Component& component) noexcept { return component.GetOwner(); });
    if (owner) {
        actor = owner.Value();
    }

    const auto listed = IsListedInEditor(world, actor);
    if (listed && !listed.Value()) {
        return;
    }

    const uint32 id = AgentActorId(world, ids_, actor);
    Add(Kind::Edited, id, actor == object ? 0 : ids_.IdOf(object), text);
}

void AgentChanges::OnBeforeEdit(const EditBatch&) noexcept {
}

void AgentChanges::OnEditCancelled(const EditBatch&) noexcept {
}

void AgentChanges::OnAfterEdit(const EditBatch& batch) noexcept {
    if (batch.objects.Size() > MaxObjectsPerEdit) {
        Lose();
        return;
    }

    World& world = *world_;
    String path(allocator_);
    for (const ObjectHandle object : batch.objects) {
        for (const EditItem& item : batch.items) {
            const auto formatted =
                FormatPropertyPath(world.Objects(), world.Access(), object, item.path, path);
            // 경로를 읽지 못해도 어느 객체인지는 알린다.
            AddEdit(object, formatted ? ShortPath(path.View()) : StringView());
        }
    }
}

void AgentChanges::OnUndoApplied(const EditBatch& batch) noexcept {
    if (batch.objects.Size() > MaxObjectsPerEdit) {
        Lose();
        return;
    }

    for (const ObjectHandle object : batch.objects) {
        AddEdit(object, UndoneText);
    }
}

bool AgentChanges::IsEditedSince(uint64 cursor, uint64 reader, ObjectHandle object,
                                 StringView path) const noexcept {
    if (world_ == nullptr) {
        return false;
    }

    const auto owner = world_->With<Component>(
        object, [](Component& component) noexcept { return component.GetOwner(); });
    const uint32 part = owner ? ids_.IdOf(object) : 0;
    const uint32 actor = AgentActorId(*world_, ids_, owner ? owner.Value() : object);
    const StringView field = ShortPath(path);
    for (usize index = changes_.Size(); index > 0; --index) {
        const Change& change = changes_[index - 1];
        if (change.sequence <= cursor) {
            break;
        }

        if (change.kind == Kind::Edited && change.source != reader && change.actor == actor &&
            change.part == part &&
            (change.text.IsEmpty() || change.text.View() == UndoneText ||
             EqualsIgnoringAsciiCase(change.text.View(), field))) {
            return true;
        }
    }

    return false;
}

usize AgentChanges::WriteSince(uint64 cursor, uint64 reader,
                               StringBuilderBase& out) const noexcept {
    usize written = 0;
    for (const Change& change : changes_) {
        if (change.sequence <= cursor || change.source == reader) {
            continue;
        }

        const char mark = change.kind == Kind::Added     ? '+'
                          : change.kind == Kind::Removed ? '-'
                                                         : '~';
        static_cast<void>(out.TryAppendFormat("{}#{}", mark, change.actor));
        if (change.part != 0) {
            static_cast<void>(out.TryAppendFormat("/#{}", change.part));
        }

        static_cast<void>(out.TryAppendFormat(" {}\n", change.text.View()));
        ++written;
    }

    return written;
}

} // namespace rocks::editor
