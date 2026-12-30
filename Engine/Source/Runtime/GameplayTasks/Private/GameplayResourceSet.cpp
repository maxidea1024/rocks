#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <GameplayTasks/GameplayResourceSet.generated.h>
#include <GameplayTasks/GameplayResourceSet.h>
#include <GameplayTasks/GameplayTasksLog.h>

namespace rocks {

namespace {

// 범위 밖 번호를 계약 위반으로 알린다.
bool CheckGameplayResourceId(GameplayTaskResourceId id) noexcept {
    if (id.IsValid()) {
        return true;
    }

    Log::Error(LogGameplayTasks, "Gameplay task resource id {Id} is out of range (max {Max})",
               static_cast<uint32>(id.value),
               static_cast<uint32>(GameplayTaskResourceId::MaxResources - 1));
    return false;
}

uint16 GameplayResourceBit(GameplayTaskResourceId id) noexcept {
    return static_cast<uint16>(1u << id.value);
}

} // namespace

GameplayResourceSet GameplayResourceSet::All() noexcept {
    GameplayResourceSet set;
    set.flags = 0xFFFF;
    return set;
}

GameplayResourceSet GameplayResourceSet::Of(GameplayTaskResourceId id) noexcept {
    GameplayResourceSet set;
    set.AddId(id);
    return set;
}

GameplayResourceSet& GameplayResourceSet::AddId(GameplayTaskResourceId id) noexcept {
    if (CheckGameplayResourceId(id)) {
        flags = static_cast<uint16>(flags | GameplayResourceBit(id));
    }

    return *this;
}

GameplayResourceSet& GameplayResourceSet::RemoveId(GameplayTaskResourceId id) noexcept {
    if (CheckGameplayResourceId(id)) {
        flags = static_cast<uint16>(flags & ~GameplayResourceBit(id));
    }

    return *this;
}

bool GameplayResourceSet::HasId(GameplayTaskResourceId id) const noexcept {
    return CheckGameplayResourceId(id) && (flags & GameplayResourceBit(id)) != 0;
}

Result<void> GameplayResourceSet::DescribeTo(String& out) const noexcept {
    if (flags == 0) {
        return out.TryAppend("-");
    }

    bool first = true;
    for (uint8 value = 0; value < GameplayTaskResourceId::MaxResources; ++value) {
        if ((flags & (1u << value)) == 0) {
            continue;
        }

        if (!first) {
            if (auto comma = out.TryAppend(","); !comma) {
                return comma;
            }
        }

        // 두 자리까지다(최대 15).
        char digits[2] = {};
        usize length = 0;
        if (value >= 10) {
            digits[length++] = static_cast<char>('0' + value / 10);
        }

        digits[length++] = static_cast<char>('0' + value % 10);
        if (auto appended = out.TryAppend(StringView(digits, length)); !appended) {
            return appended;
        }

        first = false;
    }

    return Result<void>::Success();
}

} // namespace rocks
