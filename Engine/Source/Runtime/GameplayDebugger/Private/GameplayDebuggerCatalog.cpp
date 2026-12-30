#include "GameplayDebuggerLog.h"

#include <Core/Move.h>
#include <Core/Text/AsciiIdentifier.h>
#include <GameplayDebugger/GameplayDebuggerCatalog.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::GameplayDebuggerCatalog)

// 디버거 항목의 목록이다(Docs/Design/GameplayDebugger 1.3절).
namespace rocks {

GameplayDebuggerCatalog::GameplayDebuggerCatalog(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

GameplayDebuggerCatalog::~GameplayDebuggerCatalog() {
    for (const Entry& entry : entries_) {
        Log::Warning(LogGameplayDebugger,
                     "The gameplay debugger is shutting down while module {Module} still offers "
                     "{Count} categories",
                     entry.owner.View(), static_cast<uint64>(entry.types.Size()));
    }
}

Result<void> GameplayDebuggerCatalog::Add(StringView owner,
                                          Span<const GameplayDebuggerCategoryType> types) noexcept {
    for (usize index = 0; index < types.Size(); ++index) {
        const StringView name = types[index].name;
        // 이름은 사용자 설정의 쉼표 목록에 그대로 적힌다.
        const bool isValid = IsAsciiIdentifier(name) && types[index].create != nullptr &&
                             types[index].slot < GameplayDebuggerMaxSlots;
        if (!isValid) {
            Log::Error(LogGameplayDebugger,
                       "Module {Module} offers the gameplay debugger category \"{Category}\", but "
                       "a category needs a name of letters, digits and underscores, a create "
                       "function and a slot below {Limit}",
                       owner, name, GameplayDebuggerMaxSlots);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Entry* const existing = FindEntry(name);
        bool isTwice = existing != nullptr;
        for (usize earlier = 0; earlier < index; ++earlier) {
            isTwice = isTwice || EqualsIgnoringAsciiCase(types[earlier].name, name);
        }

        if (isTwice) {
            Log::Error(LogGameplayDebugger,
                       "Module {Module} offers the gameplay debugger category {Category}, but "
                       "module {Existing} already does",
                       owner, name, existing != nullptr ? existing->owner.View() : owner);
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    Entry entry(allocator_);
    entry.types = types;
    if (auto copied = entry.owner.TryAssign(owner); !copied) {
        return copied;
    }

    return entries_.TryPushBack(Move(entry));
}

void GameplayDebuggerCatalog::Remove(Span<const GameplayDebuggerCategoryType> types) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].types.Data() == types.Data()) {
            (void)entries_.TryRemoveAt(index);
            return;
        }
    }
}

Result<void>
GameplayDebuggerCatalog::Collect(Array<GameplayDebuggerCategoryType>& out) const noexcept {
    for (const Entry& entry : entries_) {
        if (auto added = out.TryAppend(entry.types); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

const GameplayDebuggerCatalog::Entry*
GameplayDebuggerCatalog::FindEntry(StringView category) const noexcept {
    for (const Entry& entry : entries_) {
        for (const GameplayDebuggerCategoryType& type : entry.types) {
            if (EqualsIgnoringAsciiCase(type.name, category)) {
                return &entry;
            }
        }
    }

    return nullptr;
}

} // namespace rocks
