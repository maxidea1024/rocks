#include "DebuggerPlayer.h"

#include "DebuggerChoices.h"
#include "GameplayDebuggerLog.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <GameplayDebugger/GameplayDebuggerCatalog.h>
#include <GameplayDebugger/GameplayDebuggerContext.h>
#include <World/Actor.h>
#include <World/ObjectName.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

constexpr double MillisecondsPerSecond = 1000.0;

usize FindBySlot(const Array<DebuggerCategory>& categories, usize slot) noexcept {
    usize index = 0;
    while (index < categories.Size() && categories[index].slot != slot) {
        ++index;
    }

    return index;
}

usize FirstFreeSlot(const Array<DebuggerCategory>& categories) noexcept {
    usize slot = 0;
    while (FindBySlot(categories, slot) < categories.Size()) {
        ++slot;
    }

    return slot;
}

bool IsSameKey(const GameplayDebuggerKey& left, const GameplayDebuggerKey& right) noexcept {
    return left.key == right.key && left.shift == right.shift && left.control == right.control &&
           left.alt == right.alt;
}

} // namespace

DebuggerPlayer::DebuggerPlayer(Allocator& allocator, ObjectHandle localPlayer) noexcept
    : input(allocator), allocator_(allocator), localPlayer_(localPlayer), targetName_(allocator),
      categories_(allocator), bindings_(allocator) {
}

Result<void> DebuggerPlayer::Prepare(const GameplayDebuggerCatalog& catalog,
                                     const DebuggerKeys& keys,
                                     const DebuggerChoices& choices) noexcept {
    if (isPrepared_) {
        return Result<void>::Success();
    }

    Array<GameplayDebuggerCategoryType> types(allocator_);
    if (auto listed = catalog.Collect(types); !listed) {
        return listed;
    }

    // 자리를 적은 항목이 먼저 받는다.
    Array<DebuggerCategory> categories(allocator_);
    for (const GameplayDebuggerCategoryType& type : types) {
        const bool isPlaced =
            type.slot >= 0 &&
            FindBySlot(categories, static_cast<usize>(type.slot)) == categories.Size();
        if (isPlaced) {
            if (auto added = AddCategory(categories, type, static_cast<usize>(type.slot), choices);
                !added) {
                return added;
            }
        }
    }

    for (const GameplayDebuggerCategoryType& type : types) {
        bool isAdded = false;
        for (const DebuggerCategory& category : categories) {
            isAdded = isAdded || category.type.name == type.name;
        }

        if (!isAdded) {
            if (auto added = AddCategory(categories, type, FirstFreeSlot(categories), choices);
                !added) {
                return added;
            }
        }
    }

    Array<DebuggerKeyBinding> bindings(allocator_);
    if (auto bound = BindKeys(categories, keys, bindings); !bound) {
        return bound;
    }

    categories_ = Move(categories);
    bindings_ = Move(bindings);
    isPrepared_ = true;
    return Result<void>::Success();
}

Result<void> DebuggerPlayer::AddCategory(Array<DebuggerCategory>& categories,
                                         const GameplayDebuggerCategoryType& type, usize slot,
                                         const DebuggerChoices& choices) const noexcept {
    DebuggerCategory category;
    category.type = type;
    category.slot = slot;
    category.isEnabled = choices.IsEnabled(type);
    auto object = type.create(allocator_);
    if (!object && object.Error() != ErrorCode::OutOfMemory) {
        // 항목 하나가 나머지를 막지 않는다.
        Log::Error(LogGameplayDebugger,
                   "The gameplay debugger category {Category} could not be created: {Error}",
                   type.name, ErrorCodeName(object.Error()));
        return Result<void>::Success();
    }

    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto report = UniquePtr<GameplayDebuggerReport>::TryMake(allocator_, allocator_);
    if (!report) {
        return Result<void>::Failure(report.Error());
    }

    category.object = Move(object.Value());
    category.report = Move(report.Value());
    usize at = 0;
    while (at < categories.Size() && categories[at].slot < slot) {
        ++at;
    }

    return categories.TryInsert(Move(category), at);
}

Result<void> DebuggerPlayer::BindKeys(const Array<DebuggerCategory>& categories,
                                      const DebuggerKeys& keys,
                                      Array<DebuggerKeyBinding>& bindings) const noexcept {
    for (usize category = 0; category < categories.Size(); ++category) {
        const GameplayDebuggerCategoryType& type = categories[category].type;
        for (usize index = 0; index < type.keys.Size(); ++index) {
            const GameplayDebuggerKey& key = type.keys[index];
            // 본체의 키는 Shift, Ctrl, Alt와 관계없이 본체가 받는다.
            bool isTaken = keys.Contains(key.key);
            for (const DebuggerKeyBinding& binding : bindings) {
                isTaken = isTaken || IsSameKey(binding.key, key);
            }

            if (isTaken) {
                Log::Warning(LogGameplayDebugger,
                             "Key {Index} of the gameplay debugger category {Category} is already "
                             "in use and does nothing",
                             static_cast<uint64>(index), type.name);
                continue;
            }

            DebuggerKeyBinding binding;
            binding.key = key;
            binding.category = category;
            binding.keyIndex = index;
            binding.isEnabled = categories[category].isEnabled;
            if (auto added = bindings.TryPushBack(binding); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void DebuggerPlayer::SetActive(bool isActive) noexcept {
    isActive_ = isActive;
    for (DebuggerCategory& category : categories_) {
        category.report->Clear();
        category.isStale = true;
    }
}

void DebuggerPlayer::SetTarget(World& world, ObjectHandle target) noexcept {
    // 사라진 대상은 이름만 남아 있으므로(CheckTarget) 대상이 그대로여도 이름은 다시 정한다.
    const bool isChanged = target != target_;
    target_ = target;
    targetName_.Clear();
    if (!target.IsNull()) {
        char buffer[256];
        FixedStringBuilder name(buffer);
        AppendObjectName(world, target, name);
        // 이름을 담지 못하면 화면의 이름만 빈다.
        (void)targetName_.TryAssign(name.View());
    }

    if (!isChanged) {
        return;
    }

    for (DebuggerCategory& category : categories_) {
        category.object->OnTargetChanged();
        category.isStale = true;
    }
}

void DebuggerPlayer::CheckTarget(World& world) noexcept {
    if (target_.IsNull()) {
        return;
    }

    const Result<ActorState> state = world.GetActorState(target_);
    if (state && state.Value() != ActorState::PendingDestroy) {
        return;
    }

    // 이름은 남긴다.
    target_ = {};
    for (DebuggerCategory& category : categories_) {
        category.object->OnTargetChanged();
        category.isStale = true;
    }
}

usize DebuggerPlayer::FindCategory(StringView name) const noexcept {
    usize index = 0;
    while (index < categories_.Size() &&
           !EqualsIgnoringAsciiCase(categories_[index].type.name, name)) {
        ++index;
    }

    return index;
}

usize DebuggerPlayer::FindSlot(usize slot) const noexcept {
    return FindBySlot(categories_, row_ * DebuggerSlotsPerRow + slot);
}

void DebuggerPlayer::SetCategoryEnabled(usize index, bool isEnabled) noexcept {
    DebuggerCategory& category = categories_[index];
    category.isEnabled = isEnabled;
    category.isStale = true;
    category.report->Clear();
    for (DebuggerKeyBinding& binding : bindings_) {
        if (binding.category == index) {
            binding.isEnabled = isEnabled;
        }
    }
}

usize DebuggerPlayer::RowCount() const noexcept {
    return categories_.IsEmpty() ? 1 : categories_.Last().slot / DebuggerSlotsPerRow + 1;
}

void DebuggerPlayer::MoveRow(bool forward) noexcept {
    const usize count = RowCount();
    row_ = (row_ + (forward ? 1 : count - 1)) % count;
}

GameplayDebuggerContext DebuggerPlayer::MakeContext(World& world) const noexcept {
    return GameplayDebuggerContext{.world = world,
                                   .player = controller,
                                   .playerPawn = pawn,
                                   .target = target_,
                                   .viewLocation = viewLocation,
                                   .viewDirection = viewDirection};
}

void DebuggerPlayer::PressKey(World& world, usize binding) noexcept {
    if (binding >= bindings_.Size() || !bindings_[binding].isEnabled) {
        return;
    }

    DebuggerCategory& category = categories_[bindings_[binding].category];
    const GameplayDebuggerContext context = MakeContext(world);
    category.object->OnKey(context, bindings_[binding].keyIndex);
    category.isStale = true;
}

void DebuggerPlayer::Collect(World& world, double now) noexcept {
    const GameplayDebuggerContext context = MakeContext(world);
    for (DebuggerCategory& category : categories_) {
        if (!category.isEnabled) {
            continue;
        }

        if (category.type.needsTarget && target_.IsNull()) {
            category.report->Clear();
            category.isStale = true;
            continue;
        }

        const double interval =
            static_cast<double>(category.type.intervalMilliseconds) / MillisecondsPerSecond;
        if (category.isStale || now - category.collectedAt >= interval) {
            category.isStale = false;
            category.collectedAt = now;
            category.report->Clear();
            category.object->Collect(context, *category.report);
        }
    }
}

} // namespace rocks::detail
