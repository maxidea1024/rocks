#include "InlineObjectSweep.h"

#include "../AssetEditing/AssetSubobjectStep.h"
#include "../Commands/CommandValidation.h"
#include "InlineObjectFields.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>

namespace rocks::editor::detail {

namespace {

const FieldSchema* FindField(const TypeSchema& schema, Guid id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

} // namespace

InlineObjectSweep::InlineObjectSweep(Allocator& allocator, EditDocument& document) noexcept
    : allocator_(allocator), document_(document), places_(allocator), before_(allocator),
      candidates_(allocator), nodes_(allocator), members_(allocator), edges_(allocator) {
}

Result<void> InlineObjectSweep::Prepare(Span<const ObjectHandle> targets,
                                        Span<const Guid> fields) noexcept {
    if (document_.InlineObjects() == nullptr) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = document_.History().Registry();
    const ObjectAccessContext& access = document_.History().Access();
    for (const ObjectHandle target : targets) {
        auto lease = registry.AcquireType(access, target);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        for (const Guid& id : fields) {
            const FieldSchema* field = FindField(lease.Value().Schema(), id);
            if (field == nullptr) {
                continue;
            }

            auto holds = HoldsInlineObjects(registry.Types(), *field);
            if (!holds) {
                return Result<void>::Failure(holds.Error());
            }

            if (!holds.Value()) {
                continue;
            }

            const Place place{target, id};
            if (auto added = places_.TryPushBack(place); !added) {
                return added;
            }

            if (auto collected = Collect(place, before_); !collected) {
                return collected;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> InlineObjectSweep::Track(const InlineObjectRemoval& created) noexcept {
    return before_.TryPushBack(created);
}

Result<void> InlineObjectSweep::Collect(const Place& place,
                                        Array<InlineObjectRemoval>& out) const noexcept {
    ObjectRegistry& registry = document_.History().Registry();
    const ObjectAccessContext& access = document_.History().Access();
    auto lease = registry.AcquireType(access, place.holder);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const FieldSchema* field = FindField(lease.Value().Schema(), place.field);
    if (field == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<ObjectHandle> objects(allocator_);
    if (auto read = AppendInlineObjects(registry, access, place.holder, *field, objects); !read) {
        return read;
    }

    for (const ObjectHandle object : objects) {
        if (auto added = out.TryPushBack({object, place.holder, place.field}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> InlineObjectSweep::FindCandidates() noexcept {
    Array<InlineObjectRemoval> after(allocator_);
    for (const Place& place : places_) {
        if (auto collected = Collect(place, after); !collected) {
            return collected;
        }
    }

    // 지금 가리키는 객체와 이미 본 객체다.
    HashSet<ObjectHandle> seen(allocator_);
    for (const InlineObjectRemoval& entry : after) {
        if (auto added = seen.Add(entry.object); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    ObjectRegistry& registry = document_.History().Registry();
    const ObjectAccessContext& access = document_.History().Access();
    for (const InlineObjectRemoval& entry : before_) {
        if (seen.Contains(entry.object)) {
            continue;
        }

        if (auto added = seen.Add(entry.object); !added) {
            return Result<void>::Failure(added.Error());
        }

        auto state = registry.InspectLifecycle(access, entry.object);
        if (!state || state.Value() != ObjectLifecycle::Alive) {
            continue;
        }

        auto outer = registry.GetOuter(access, entry.object);
        auto origin = registry.GetOrigin(access, entry.object);
        if (!outer || !origin) {
            return Result<void>::Failure(outer ? origin.Error() : outer.Error());
        }

        // 다른 객체의 것이나 타입이 만든 것은 이 필드가 갖지 않는다.
        if (outer.Value() != entry.holder || origin.Value() == ObjectOrigin::ClassSubobject) {
            continue;
        }

        if (auto added = candidates_.TryPushBack({.removal = entry}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> InlineObjectSweep::FindOuters() noexcept {
    ObjectRegistry& registry = document_.History().Registry();
    const ObjectAccessContext& access = document_.History().Access();
    HashMap<ObjectHandle, uint32> places(allocator_);
    for (uint32 at = 0; at < candidates_.Size(); ++at) {
        if (auto added = places.InsertOrAssign(candidates_[at].removal.object, at); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (Candidate& candidate : candidates_) {
        for (ObjectHandle at = candidate.removal.holder; !at.IsNull();) {
            if (const uint32* found = places.Find(at); found != nullptr) {
                candidate.outer = *found;
                break;
            }

            auto outer = registry.GetOuter(access, at);
            if (!outer) {
                return Result<void>::Failure(outer.Error());
            }

            at = outer.Value();
        }
    }

    return Result<void>::Success();
}

Result<void> InlineObjectSweep::CollectMembers() noexcept {
    if (auto found = FindOuters(); !found) {
        return found;
    }

    ObjectRegistry& registry = document_.History().Registry();
    const ObjectAccessContext& access = document_.History().Access();
    Array<ObjectHandle> inside(allocator_);
    for (uint32 at = 0; at < candidates_.Size(); ++at) {
        inside.Clear();
        if (auto collected =
                CollectAssetSubtree(registry, access, candidates_[at].removal.object, inside);
            !collected) {
            return collected;
        }

        // 다른 후보 안의 것은 그 후보가 이미 모은다.
        if (candidates_[at].outer == NoOuter) {
            if (auto added = nodes_.TryAppend(inside.View()); !added) {
                return added;
            }
        }

        for (const ObjectHandle object : inside) {
            // 이 후보 안의 더 안쪽 후보가 먼저 가져갔으면 둔다.
            bool deeper = false;
            if (const uint32* held = members_.Find(object); held != nullptr) {
                for (uint32 up = candidates_[*held].outer; up != NoOuter && !deeper;
                     up = candidates_[up].outer) {
                    deeper = up == at;
                }
            }

            if (!deeper) {
                if (auto added = members_.InsertOrAssign(object, at); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }
        }
    }

    return Result<void>::Success();
}

usize InlineObjectSweep::CandidateOf(ObjectHandle object) const noexcept {
    const uint32* at = members_.Find(object);
    return at != nullptr ? *at : candidates_.Size();
}

Result<void> InlineObjectSweep::CollectEdges() noexcept {
    ObjectRegistry& registry = document_.History().Registry();
    const ObjectAccessContext& access = document_.History().Access();
    Array<StrongReferenceField> found(allocator_);
    if (auto collected = CollectStrongReferrers(registry, access, nodes_.View(), found);
        !collected) {
        return collected;
    }

    // 필드 하나의 기록에서 handle을 모두 본다. 바꾸지는 않는다.
    struct Visit {
        InlineObjectSweep& sweep;
        ObjectHandle owner{};
        Result<void> done = Result<void>::Success();
    };

    for (const StrongReferenceField& entry : found) {
        if (entry.shape == UndoReferenceShape::None) {
            edges_.Clear();
            return CollectEdgesByCandidate();
        }

        UndoReferenceValue value(registry.ObjectAllocator());
        if (auto captured =
                CaptureUndoReferences(registry, access, entry.owner, entry.field, value);
            !captured) {
            return captured;
        }

        Visit visit{.sweep = *this, .owner = entry.owner};
        (void)value.ReplaceTargets(
            +[](void* user, ObjectHandle handle) noexcept {
                auto& at = *static_cast<Visit*>(user);
                const usize candidate = at.sweep.CandidateOf(handle);
                if (at.done && candidate < at.sweep.candidates_.Size()) {
                    at.done =
                        at.sweep.edges_.TryPushBack({at.owner, static_cast<uint32>(candidate)});
                }

                return handle;
            },
            &visit);
        if (!visit.done) {
            return Move(visit.done);
        }
    }

    return Result<void>::Success();
}

Result<void> InlineObjectSweep::CollectEdgesByCandidate() noexcept {
    ObjectRegistry& registry = document_.History().Registry();
    const ObjectAccessContext& access = document_.History().Access();
    Array<ObjectHandle> nodes(allocator_);
    Array<StrongReferrer> referrers(allocator_);
    for (usize at = 0; at < candidates_.Size(); ++at) {
        nodes.Clear();
        referrers.Clear();
        if (auto collected =
                CollectAssetSubtree(registry, access, candidates_[at].removal.object, nodes);
            !collected) {
            return collected;
        }

        if (auto found = registry.FindStrongReferrers(access, nodes.View(), referrers); !found) {
            return found;
        }

        for (const StrongReferrer& referrer : referrers) {
            if (auto added = edges_.TryPushBack({referrer.owner, static_cast<uint32>(at)});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void InlineObjectSweep::KeepReachable() noexcept {
    for (bool changed = true; changed;) {
        changed = false;
        for (const Edge& edge : edges_) {
            Candidate& target = candidates_[edge.candidate];
            const usize owner = CandidateOf(edge.owner);
            if (!target.kept && owner != edge.candidate &&
                (owner == candidates_.Size() || candidates_[owner].kept)) {
                target.kept = true;
                changed = true;
            }
        }

        // 안쪽 후보를 남기려면 그것을 담은 후보도 남아야 한다.
        for (const Candidate& candidate : candidates_) {
            if (candidate.kept && candidate.outer != NoOuter &&
                !candidates_[candidate.outer].kept) {
                candidates_[candidate.outer].kept = true;
                changed = true;
            }
        }
    }
}

bool InlineObjectSweep::LinksRemoved(void* user, ObjectHandle owner, ObjectHandle target) noexcept {
    const auto& sweep = *static_cast<const InlineObjectSweep*>(user);
    const usize from = sweep.CandidateOf(owner);
    const usize to = sweep.CandidateOf(target);
    const usize none = sweep.candidates_.Size();
    return from != none && to != none && from != to && !sweep.candidates_[from].kept &&
           !sweep.candidates_[to].kept;
}

Result<void> InlineObjectSweep::CutLinks() noexcept {
    bool linked = false;
    for (const Edge& edge : edges_) {
        const usize owner = CandidateOf(edge.owner);
        linked = linked || (owner != candidates_.Size() && owner != edge.candidate &&
                            !candidates_[owner].kept && !candidates_[edge.candidate].kept);
    }

    if (!linked) {
        return Result<void>::Success();
    }

    // 지울 후보가 가진 필드 가운데 다른 지울 후보를 가리키는 객체의 것만 본다. 남긴 객체나 제 안만
    // 가리키는 객체의 끊을 수 없는 모양은 상관이 없다.
    const auto removedOwner = +[](void* user, const StrongReferenceField& entry) noexcept {
        const auto& sweep = *static_cast<const InlineObjectSweep*>(user);
        const usize owner = sweep.CandidateOf(entry.owner);
        if (owner == sweep.candidates_.Size() || sweep.candidates_[owner].kept) {
            return false;
        }

        for (const Edge& edge : sweep.edges_) {
            if (edge.owner == entry.owner && edge.candidate != owner &&
                !sweep.candidates_[edge.candidate].kept) {
                return true;
            }
        }

        return false;
    };
    auto cut = document_.History().CutStrongReferences(nodes_.View(), removedOwner,
                                                       &InlineObjectSweep::LinksRemoved, this);
    return cut ? Result<void>::Success() : Result<void>::Failure(cut.Error());
}

Result<void> InlineObjectSweep::Run() noexcept {
    if (before_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto found = FindCandidates(); !found || candidates_.IsEmpty()) {
        return found;
    }

    if (auto collected = CollectMembers(); !collected) {
        return collected;
    }

    if (auto collected = CollectEdges(); !collected) {
        return collected;
    }

    KeepReachable();
    Array<InlineObjectRemoval> removed(allocator_);
    for (const Candidate& candidate : candidates_) {
        // 지울 후보 안의 것은 그 후보와 함께 지워진다.
        const bool inside = candidate.outer != NoOuter && !candidates_[candidate.outer].kept;
        if (!candidate.kept && !inside) {
            if (auto added = removed.TryPushBack(candidate.removal); !added) {
                return added;
            }
        }
    }

    if (removed.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto cut = CutLinks(); !cut) {
        return cut;
    }

    return document_.InlineObjects()->Destroy(removed.View());
}

void CloseInlineEdit(InlineObjectSweep& sweep, TransactionHistory& history, uint64 transaction,
                     bool nested, StringView title, CommandResult& result) noexcept {
    auto swept = sweep.Run();
    if (swept) {
        CloseScope(history, transaction);
        return;
    }

    if (nested) {
        Log::Warning(LogEditorBackend,
                     "Inline objects that are no longer referenced could not be deleted ({Error}); "
                     "they stay in the asset",
                     ErrorCodeName(swept.Error()));
        CloseScope(history, transaction);
        return;
    }

    if (CancelFailedEdit(history, transaction, title)) {
        result.outcome = {};
    }

    Fail(result, swept.Error());
}

} // namespace rocks::editor::detail
