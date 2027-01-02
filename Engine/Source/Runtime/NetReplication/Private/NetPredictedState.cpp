#include <NetReplication/NetPredictedState.h>

#include <NetBase/NetMemory.h>

namespace rocks::net {

NetPredictedState::NetPredictedState() noexcept : cells_(NetAllocator()) {
}

NetPredictedState::~NetPredictedState() {
    Reset();
}

NetPredictedState::NetPredictedState(NetPredictedState&& other) noexcept
    : schema_(other.schema_), cells_(Move(other.cells_)), refused_(other.refused_) {
    other.schema_ = nullptr;
}

NetPredictedState& NetPredictedState::operator=(NetPredictedState&& other) noexcept {
    if (this != &other) {
        Reset();
        schema_ = other.schema_;
        cells_ = Move(other.cells_);
        refused_ = other.refused_;
        other.schema_ = nullptr;
    }

    return *this;
}

void NetPredictedState::Reset() noexcept {
    if (schema_ != nullptr) {
        schema_->ReleaseState(State());
        schema_ = nullptr;
    }
}

Result<void> NetPredictedState::TryBegin(const NetSchema& schema) noexcept {
    static_assert(alignof(uint64) >= NetStateAlignment);
    Reset();
    const usize words = (schema.StateSize() + sizeof(uint64) - 1) / sizeof(uint64);
    if (words > cells_.Size()) {
        if (auto sized = cells_.TryResize(words); !sized) {
            return sized;
        }
    }

    schema_ = &schema;
    refused_ = {};
    schema.InitializeState(State());
    return Result<void>::Success();
}

} // namespace rocks::net
