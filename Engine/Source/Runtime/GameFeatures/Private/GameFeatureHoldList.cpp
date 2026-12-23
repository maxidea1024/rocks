#include "GameFeatureHoldList.h"

#include <Core/Text/StringBuilder.h>
#include <GameFeatures/GameFeatureDeactivation.h>

namespace rocks {
namespace detail {

Result<uint64> GameFeatureHoldList::Add(StringView reason) noexcept {
    Entry entry(allocator_);
    if (auto copied = entry.reason.TryAssign(reason); !copied) {
        return Result<uint64>::Failure(copied.Error());
    }

    entry.serial = nextSerial_;
    if (auto pushed = holds_.TryPushBack(Move(entry)); !pushed) {
        return Result<uint64>::Failure(pushed.Error());
    }

    return Result<uint64>::Success(nextSerial_++);
}

void GameFeatureHoldList::Remove(uint64 serial) noexcept {
    for (usize index = 0; index < holds_.Size(); ++index) {
        if (holds_[index].serial == serial) {
            (void)holds_.TryRemoveAt(index);
            return;
        }
    }
}

Result<void> GameFeatureHoldList::Describe(StringBuilderBase& out) const noexcept {
    for (usize index = 0; index < holds_.Size(); ++index) {
        if (auto written = out.TryAppendFormat("{}{}", index == 0 ? StringView() : StringView(", "),
                                               holds_[index].reason.View());
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

} // namespace detail

// --- GameFeatureHold ---

GameFeatureHold::GameFeatureHold() noexcept = default;

GameFeatureHold::GameFeatureHold(const SharedPtr<detail::GameFeatureHoldList>& list,
                                 uint64 serial) noexcept
    : list_(list), serial_(serial) {
}

GameFeatureHold::~GameFeatureHold() {
    Reset();
}

GameFeatureHold::GameFeatureHold(GameFeatureHold&& other) noexcept
    : list_(Move(other.list_)), serial_(other.serial_) {
}

GameFeatureHold& GameFeatureHold::operator=(GameFeatureHold&& other) noexcept {
    if (this != &other) {
        Reset();
        list_ = Move(other.list_);
        serial_ = other.serial_;
    }

    return *this;
}

bool GameFeatureHold::IsValid() const noexcept {
    return static_cast<bool>(list_);
}

void GameFeatureHold::Reset() noexcept {
    if (list_) {
        list_->Remove(serial_);
        list_.Reset();
    }
}

// --- GameFeatureDeactivation ---

GameFeatureDeactivation::GameFeatureDeactivation(
    StringView feature, Engine& engine,
    const SharedPtr<detail::GameFeatureHoldList>& holds) noexcept
    : feature_(feature), engine_(engine), holds_(holds) {
}

GameFeatureDeactivation::~GameFeatureDeactivation() = default;

Result<GameFeatureHold> GameFeatureDeactivation::Hold(StringView reason) noexcept {
    if (reason.IsEmpty()) {
        return Result<GameFeatureHold>::Failure(ErrorCode::InvalidArgument);
    }

    auto serial = holds_->Add(reason);
    if (!serial) {
        return Result<GameFeatureHold>::Failure(serial.Error());
    }

    return Result<GameFeatureHold>::Success(GameFeatureHold(holds_, serial.Value()));
}

} // namespace rocks
