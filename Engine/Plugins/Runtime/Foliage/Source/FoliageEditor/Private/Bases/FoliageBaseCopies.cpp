#include "FoliageBaseCopies.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageBaseIndex.h"

#include <EditorBackend/Transactions/TransactionHistory.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

Result<void> FoliageBaseCopies::Read(const editor::TransactionHistory& history) noexcept {
    Array<editor::CopiedObject> copied(FoliageAllocator());
    if (auto listed = history.CollectOpenCopies(copied); !listed) {
        return listed;
    }

    if (auto sized = pairs_.TryResize(copied.Size()); !sized) {
        return sized;
    }

    // 뒤에서부터 앞에 이으면 차례가 그대로다.
    for (usize index = copied.Size(); index-- > 0;) {
        const editor::CopiedObject& pair = copied[index];
        pairs_[index].copy = pair.copy;
        if (usize* const first = firsts_.Find(pair.source)) {
            pairs_[index].next = *first;
            *first = index;
            continue;
        }

        pairs_[index].next = pairs_.Size();
        if (auto added = firsts_.Insert(pair.source, index); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

usize FoliageBaseCopies::FirstOf(ObjectHandle source) const noexcept {
    const usize* const first = source.IsNull() ? nullptr : firsts_.Find(source);
    return first != nullptr ? *first : pairs_.Size();
}

Result<void> FoliageBaseCopies::Find(const FoliageBaseCell& cell, const FoliageBaseStart& base,
                                     Array<ObjectHandle>& out) const noexcept {
    using Out = Result<void>;
    out.Clear();
    Array<Place> places(FoliageAllocator());
    const auto add = [&](ObjectHandle component, ObjectHandle owner) noexcept -> Out {
        for (const Place& known : places) {
            if (known.component == component) {
                return Out::Success();
            }
        }

        const bool isAlive = static_cast<bool>(
            world_.With<SceneComponent>(component, [&owner](const SceneComponent& value) noexcept {
                owner = value.GetOwner();
            }));
        if (auto pushed = places.TryPushBack(Place{component, owner}); !pushed) {
            return pushed;
        }

        return isAlive && places.Size() > 1 ? out.TryPushBack(component) : Out::Success();
    };
    if (auto added = add(base.component, base.owner); !added) {
        return added;
    }

    // 찾은 사본도 다시 원본으로 본다.
    for (usize at = 0; at < places.Size(); ++at) {
        const Place place = places[at];
        for (usize index = FirstOf(place.component); index < pairs_.Size();
             index = pairs_[index].next) {
            if (auto added = add(pairs_[index].copy, {}); !added) {
                return added;
            }
        }

        for (usize index = FirstOf(place.owner); index < pairs_.Size();
             index = pairs_[index].next) {
            auto found =
                FoliageBaseIndex::FindComponentIn(world_, cell, base.row, pairs_[index].copy);
            if (!found) {
                return Out::Failure(found.Error());
            }

            if (found.Value().IsNull()) {
                continue;
            }

            if (auto added = add(found.Value(), {}); !added) {
                return added;
            }
        }
    }

    return Out::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
