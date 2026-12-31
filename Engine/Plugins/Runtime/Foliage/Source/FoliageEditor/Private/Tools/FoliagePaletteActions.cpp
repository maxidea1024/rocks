#include "FoliagePaletteActions.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Palette/FoliagePalette.h"
#include "../Selection/FoliagePlacedKeys.h"
#include "FoliageToolContext.h"
#include "FoliageTypeOpener.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <FoliageTools/Actors/FoliageActorEdits.h>
#include <FoliageTools/Edit/FoliageTypeEdits.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <Object/ObjectAccessContext.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView AddTitle = "Add Foliage Type";
constexpr StringView RemoveTitle = "Remove Foliage Type";
constexpr StringView ReplaceTitle = "Replace Foliage Type";
constexpr StringView UpdateTitle = "Update Foliage Actors";
constexpr StringView IncludeTitle = "Include Actors in Foliage";
constexpr StringView ExcludeTitle = "Exclude Actors from Foliage";

// types 가운데 목록에 있고 클래스를 고른 액터 타입마다 work(type, source)를 부른다. work는
// Result<usize>를 준다. 합을 돌려준다. 여럿을 골랐을 때 아직 다 만들지 않은 타입이 나머지를 막지
// 않는다.
template <class Work>
Result<usize> ForEachActorType(FoliageToolContext& context, Span<const AssetId> types,
                               const Work& work) noexcept {
    using Out = Result<usize>;
    usize total = 0;
    for (const AssetId& type : types) {
        const FoliageToolType* const entry = context.types.Find(type);
        if (entry == nullptr || !entry->isActor) {
            continue;
        }

        auto source = context.sources.Open(type);
        if (!source) {
            return Out::Failure(source.Error());
        }

        ObjectAccessScope scope(source.Value().registry->OwnerAccess());
        auto done = WithOpenFoliageType<FoliageTypeActor>(
            source.Value(), [&](const FoliageTypeActor& value) noexcept -> Result<void> {
                if (value.actorClass.IsNull()) {
                    return Result<void>::Success();
                }

                auto count = work(entry->type, value);
                total += count ? count.Value() : 0;
                return count ? Result<void>::Success() : Result<void>::Failure(count.Error());
            });
        if (!done) {
            return Out::Failure(done.Error());
        }
    }

    return Out::Success(total);
}

Result<bool> IsAnyChanged(const Result<usize>& count) noexcept {
    return count ? Result<bool>::Success(count.Value() > 0) : Result<bool>::Failure(count.Error());
}

} // namespace

template <class Work>
bool FoliagePaletteActions::Run(StringView title, StringView what, const Work& work) noexcept {
    if (!context_.CanEditLevel()) {
        context_.Notify(FoliageEditNoticeKind::LevelLocked);
        return false;
    }

    if (!context_.BeginEdit(title)) {
        return false;
    }

    const Result<bool> changed = work();
    context_.sink.End(changed && changed.Value());
    if (!changed) {
        context_.Fail(what, changed.Error());
    }

    return changed.IsOk();
}

// --- 목록

bool FoliagePaletteActions::Add(Span<const SoftObjectRef<FoliageType>> types) noexcept {
    const bool isAdded = Run(AddTitle, "added to the palette", [&]() noexcept {
        return EditFoliagePalette(context_.world, context_.history, {.added = types});
    });
    if (!isAdded) {
        return false;
    }

    // 다른 레벨에서 꺼 둔 타입일 수 있다. 목록에 들어가야 켤 수 있다.
    if (auto listed = context_.types.Refresh(); !listed) {
        context_.Fail("listed", listed.Error());
        return false;
    }

    for (const SoftObjectRef<FoliageType>& type : types) {
        (void)context_.types.SetEnabled(type.asset, true);
    }

    return true;
}

void FoliagePaletteActions::Remove(Span<const AssetId> types) noexcept {
    if (types.IsEmpty()) {
        return;
    }

    (void)Run(RemoveTitle, "removed", [&]() noexcept -> Result<bool> {
        usize removed = 0;
        for (const AssetId& type : types) {
            const FoliageToolType* const entry = context_.types.Find(type);
            if (entry == nullptr || entry->placed == 0) {
                continue;
            }

            auto done = RemoveFoliageType(context_.world, entry->type, context_.sink);
            if (!done) {
                return Result<bool>::Failure(done.Error());
            }

            removed += done.Value().changed;
        }

        auto edited = EditFoliagePalette(context_.world, context_.history, {.removed = types});
        return edited ? Result<bool>::Success(edited.Value() || removed > 0)
                      : Result<bool>::Failure(edited.Error());
    });
}

// --- 바꾸기

void FoliagePaletteActions::Replace(Span<const AssetId> from,
                                    const SoftObjectRef<FoliageType>& to) noexcept {
    // to가 목록의 것이면 Forget이 없앨 수 있다.
    SoftObjectRef<FoliageType> next(FoliageAllocator());
    const auto copied = next.TryAssign(to.asset, to.objectPath.View());
    Forget();
    if (!copied) {
        context_.Fail("replaced", copied.Error());
        return;
    }

    if (!context_.CanEditLevel()) {
        context_.Notify(FoliageEditNoticeKind::LevelLocked);
        return;
    }

    const bool isNew = context_.types.Find(next.asset) == nullptr;
    const auto start = [&]() noexcept -> Result<void> {
        for (const AssetId& type : from) {
            if (type == next.asset) {
                continue;
            }

            if (auto kept = replaced_.TryPushBack(type); !kept) {
                return kept;
            }
        }

        if (replaced_.IsEmpty()) {
            return Result<void>::Success();
        }

        replacement_ = Move(next);
        isReplacementNew_ = isNew;
        return context_.types.Pin(replacement_);
    };
    if (auto started = start(); !started) {
        Forget();
        context_.Fail("replaced", started.Error());
        return;
    }

    if (NeedsTick()) {
        // 놓인 것을 새 타입의 지금 값으로 고친다.
        context_.types.Reread(Span<const AssetId>(&replacement_.asset, 1));
    }
}

void FoliagePaletteActions::Tick() noexcept {
    // 칠하는 동안에는 되돌리기를 열 수 없다.
    if (!NeedsTick() || context_.history.IsOpen()) {
        return;
    }

    const FoliageToolType* const entry = context_.types.Find(replacement_.asset);
    if (entry != nullptr && entry->isStale) {
        return;
    }

    if (entry == nullptr || !entry->paint || entry->problem != ErrorCode::None) {
        context_.Notify(FoliageEditNoticeKind::TypesBroken);
    } else {
        RunReplace();
    }

    Forget();
}

void FoliagePaletteActions::RunReplace() noexcept {
    const FoliagePaintType& to = *context_.types.Find(replacement_.asset)->paint;
    const bool isEnabled = IsEnabled(replaced_.View());
    const bool isReplaced = Run(ReplaceTitle, "replaced", [&]() noexcept -> Result<bool> {
        for (const AssetId& type : replaced_) {
            const FoliageToolType* const entry = context_.types.Find(type);
            if (entry == nullptr || entry->placed == 0) {
                continue;
            }

            auto done = ReplaceFoliageType(context_.world, entry->type, to, context_.sink);
            if (!done) {
                return Result<bool>::Failure(done.Error());
            }
        }

        auto edited =
            EditFoliagePalette(context_.world, context_.history,
                               {.added = Span<const SoftObjectRef<FoliageType>>(&replacement_, 1),
                                .removed = replaced_.View()});
        return edited ? Result<bool>::Success(true) : Result<bool>::Failure(edited.Error());
    });
    if (isReplaced && isReplacementNew_) {
        (void)context_.types.SetEnabled(replacement_.asset, isEnabled);
    }
}

bool FoliagePaletteActions::IsEnabled(Span<const AssetId> types) const noexcept {
    for (const AssetId& type : types) {
        const FoliageToolType* const entry = context_.types.Find(type);
        if (entry != nullptr && entry->isEnabled) {
            return true;
        }
    }

    return false;
}

void FoliagePaletteActions::Forget() noexcept {
    if (!replacement_.IsNull()) {
        replacement_ = SoftObjectRef<FoliageType>(FoliageAllocator());
        context_.types.Unpin();
    }

    replaced_.Clear();
}

// --- 액터 타입

void FoliagePaletteActions::UpdateActors(Span<const AssetId> types) noexcept {
    (void)Run(UpdateTitle, "updated", [&]() noexcept {
        return IsAnyChanged(ForEachActorType(
            context_, types,
            [&](const SoftObjectRef<FoliageType>& type, const FoliageTypeActor& source) noexcept {
                return RespawnFoliageActors(context_.world, type, source, context_.sink);
            }));
    });
}

void FoliagePaletteActions::IncludeActors(Span<const AssetId> types) noexcept {
    (void)Run(IncludeTitle, "included", [&]() noexcept {
        Array<ObjectHandle> actors(FoliageAllocator());
        auto listed = Result<void>::Success();
        context_.world.ForEachActor([&](ObjectHandle actor) noexcept {
            if (listed) {
                listed = actors.TryPushBack(actor);
            }
        });
        if (!listed) {
            return Result<bool>::Failure(listed.Error());
        }

        // 클래스가 다른 것과 이미 식생인 것은 IncludeFoliageActors가 지나간다.
        return IsAnyChanged(ForEachActorType(
            context_, types,
            [&](const SoftObjectRef<FoliageType>& type, const FoliageTypeActor& source) noexcept {
                // 메시만 그리는 타입은 Actor를 갖지 않는다.
                return source.PlacesActors()
                           ? IncludeFoliageActors(context_.world, actors.View(), type, source,
                                                  context_.sink, context_.gridSize)
                           : Result<usize>::Success(0);
            }));
    });
}

void FoliagePaletteActions::ExcludeActors(Span<const AssetId> types) noexcept {
    if (types.IsEmpty()) {
        return;
    }

    (void)Run(ExcludeTitle, "excluded", [&]() noexcept {
        Array<FoliageInstanceKey> keys(FoliageAllocator());
        if (auto listed = AppendPlacedFoliage(context_.world, types, keys); !listed) {
            return Result<bool>::Failure(listed.Error());
        }

        // Actor가 없는 식생은 그대로 남는다.
        return IsAnyChanged(ExcludeFoliageActors(context_.world, keys.View(), context_.sink));
    });
}

// --- 고르기

void FoliagePaletteActions::SelectInstances(Span<const AssetId> types, bool isSelected) noexcept {
    if (types.IsEmpty()) {
        return;
    }

    Array<FoliageInstanceKey> keys(FoliageAllocator());
    const auto listed = AppendPlacedFoliage(context_.world, types, keys);
    auto next = listed ? context_.selection->current.Combine(
                             keys.View(), isSelected ? FoliageSelectionChange::Add
                                                     : FoliageSelectionChange::Remove)
                       : Result<FoliageSelection>::Failure(listed.Error());
    if (!next) {
        context_.Fail("selected", next.Error());
        return;
    }

    (void)context_.Select(Move(next.Value()));
}

Result<void> FoliagePaletteActions::AppendSelectedTypes(Array<AssetId>& out) const noexcept {
    Array<FoliageInstanceKey> keys(FoliageAllocator());
    if (auto listed = context_.selection->current.AppendPresent(context_.world, keys); !listed) {
        return listed;
    }

    return AppendFoliageTypesOf(context_.world, keys.View(), out);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
