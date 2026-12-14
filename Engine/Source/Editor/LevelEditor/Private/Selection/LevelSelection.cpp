#include "LevelSelection.h"

#include <Core/Containers/HashSet.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>

namespace rocks::editor {

namespace {

// actor가 level의 살아 있는 Actor인지다(Outliner 행과 같은 거름).
bool IsLevelSelectionActor(World& world, ObjectHandle level, ObjectHandle actor) noexcept {
    if (actor.IsNull() || world.IsPendingDestroy(actor)) {
        return false;
    }

    auto borrowed = world.Resolve<Actor>(actor);
    if (!borrowed) {
        return false;
    }

    auto resolved = borrowed.Value().Get();
    return resolved && resolved.Value()->GetLevel() == level;
}

// 결과 목록이다(넣은 Actor 집합으로 중복을 막는다).
class LevelSelectionBuilder final {
public:
    LevelSelectionBuilder(Allocator& allocator, Array<ObjectHandle>& out) noexcept
        : out_(out), added_(allocator) {
    }

    bool Contains(ObjectHandle actor) const noexcept {
        return added_.Contains(actor);
    }

    Result<void> Add(ObjectHandle actor) noexcept {
        if (added_.Contains(actor)) {
            return Result<void>::Success();
        }

        if (auto inserted = added_.Add(actor); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        return out_.TryPushBack(actor);
    }

private:
    Array<ObjectHandle>& out_;
    HashSet<ObjectHandle> added_;
};

// actor의 정확한 타입이다.
Result<TypeId> LevelSelectionTypeOf(World& world, ObjectHandle actor) noexcept {
    auto lease = world.Objects().AcquireType(world.Access(), actor);
    if (!lease) {
        return Result<TypeId>::Failure(lease.Error());
    }

    return Result<TypeId>::Success(lease.Value().Schema().id);
}

} // namespace

bool LevelSelection::NeedsSelection(LevelSelectionKind kind) noexcept {
    return kind == LevelSelectionKind::ImmediateChildren ||
           kind == LevelSelectionKind::AllDescendants || kind == LevelSelectionKind::SameClass;
}

bool LevelSelection::CanApply(const WorldDocument* document, LevelSelectionKind kind) noexcept {
    return document != nullptr && (!NeedsSelection(kind) || document->Selection().Count() != 0);
}

Result<void> LevelSelection::Collect(World& world, ObjectHandle targetLevel,
                                     LevelSelectionKind kind, Span<const ObjectHandle> selected,
                                     Array<ObjectHandle>& out) noexcept {
    out.Clear();
    if (kind == LevelSelectionKind::None) {
        return Result<void>::Success();
    }

    // 빈 대상은 영구 Level이다(배치와 같은 규칙 — OutlinerEditTarget::level).
    const ObjectHandle level = targetLevel.IsNull() ? world.PersistentLevel() : targetLevel;
    Allocator& allocator = out.GetAllocator();
    LevelSelectionBuilder builder(allocator, out);
    Result<void> failure = Result<void>::Success();
    const auto finish = [&out](Result<void> result) noexcept {
        if (!result) {
            out.Clear();
        }

        return result;
    };

    // 지금 선택 중 남길 것(대상 레벨 Actor)이다 — Invert는 그 집합을 뺀다.
    HashSet<ObjectHandle> chosen(allocator);
    for (const ObjectHandle actor : selected) {
        if (IsLevelSelectionActor(world, level, actor)) {
            if (auto inserted = chosen.Add(actor); !inserted) {
                return finish(Result<void>::Failure(inserted.Error()));
            }
        }
    }

    if (kind == LevelSelectionKind::All || kind == LevelSelectionKind::Invert) {
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            if (!failure || !IsLevelSelectionActor(world, level, actor) ||
                (kind == LevelSelectionKind::Invert && chosen.Contains(actor))) {
                return;
            }

            failure = builder.Add(actor);
        });
        return finish(Move(failure));
    }

    for (const ObjectHandle actor : selected) {
        if (chosen.Contains(actor)) {
            if (auto added = builder.Add(actor); !added) {
                return finish(Move(added));
            }
        }
    }

    if (kind == LevelSelectionKind::SameClass) {
        Array<TypeId> types(allocator);
        for (const ObjectHandle actor : selected) {
            if (!chosen.Contains(actor)) {
                continue;
            }

            auto type = LevelSelectionTypeOf(world, actor);
            if (!type) {
                return finish(Result<void>::Failure(type.Error()));
            }

            if (!types.Contains(type.Value())) {
                if (auto pushed = types.TryPushBack(type.Value()); !pushed) {
                    return finish(Move(pushed));
                }
            }
        }

        world.ForEachActor([&](ObjectHandle actor) noexcept {
            if (!failure || builder.Contains(actor) ||
                !IsLevelSelectionActor(world, level, actor)) {
                return;
            }

            auto type = LevelSelectionTypeOf(world, actor);
            if (!type) {
                failure = Result<void>::Failure(type.Error());
                return;
            }

            if (types.Contains(type.Value())) {
                failure = builder.Add(actor);
            }
        });
        return finish(Move(failure));
    }

    // 자식·자손: 부모 Actor가 넣을 부모 집합에 든 Actor를 더한다. 자손은 더한 것이 새 부모가 되도록
    // 바뀜이 없을 때까지 훑는다(레벨 훑기 순서 — 깊이마다 한 번).
    const bool recurse = kind == LevelSelectionKind::AllDescendants;
    HashSet<ObjectHandle> parents(allocator);
    for (const ObjectHandle actor : selected) {
        if (chosen.Contains(actor)) {
            if (auto inserted = parents.Add(actor); !inserted) {
                return finish(Result<void>::Failure(inserted.Error()));
            }
        }
    }

    bool grew = true;
    while (grew && failure) {
        grew = false;
        Array<ObjectHandle> found(allocator);
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            if (!failure || parents.Contains(actor) ||
                !IsLevelSelectionActor(world, level, actor)) {
                return;
            }

            const ObjectHandle parent = AttachParentActor(world, actor);
            if (!parent.IsNull() && parents.Contains(parent)) {
                failure = found.TryPushBack(actor);
            }
        });
        for (const ObjectHandle actor : found) {
            if (!failure) {
                break;
            }

            failure = builder.Add(actor);
            if (failure && recurse) {
                if (auto inserted = parents.Add(actor); !inserted) {
                    failure = Result<void>::Failure(inserted.Error());
                }

                grew = true;
            }
        }
    }

    return finish(Move(failure));
}

CommandResult LevelSelection::Apply(const OutlinerEditTarget& target,
                                    LevelSelectionKind kind) noexcept {
    CommandResult rejected;
    rejected.status = CommandStatus::Rejected;
    if (!target.IsValid()) {
        rejected.issue = CommandIssue::UnknownDocument;
        return rejected;
    }

    rejected.revision = target.document->Revision();
    const Span<const ObjectHandle> selected = target.document->Selection().Elements();
    if (NeedsSelection(kind) && selected.IsEmpty()) {
        rejected.issue = CommandIssue::NoTargets;
        return rejected;
    }

    Array<ObjectHandle> next(*target.allocator);
    if (auto collected = Collect(*target.world, target.level, kind, selected, next); !collected) {
        CommandResult failed;
        failed.status = CommandStatus::Failed;
        failed.error = collected.Error();
        failed.revision = target.document->Revision();
        return failed;
    }

    // 남길 선택이 하나도 없으면(모두 다른 레벨·파괴 대기) 선택을 비우지 않는다.
    if (NeedsSelection(kind) && next.IsEmpty()) {
        rejected.issue = CommandIssue::NoTargets;
        return rejected;
    }

    return OutlinerActions::Select(target, next.View());
}

} // namespace rocks::editor
