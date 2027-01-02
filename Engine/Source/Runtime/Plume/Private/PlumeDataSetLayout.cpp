#include "PlumeAllocator.h"

#include <Core/Move.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

namespace {

constexpr uint32 MaxComponentsPerKind = 0xFFFF;

} // namespace

PlumeDataSetLayout::PlumeDataSetLayout() noexcept : variables_(detail::PlumeAllocator()) {
}

Result<int32> PlumeDataSetLayout::AddVariable(StringView name, PlumeTypeId type,
                                              PlumeHalfColumns halfColumns) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (name.IsEmpty() || layout == nullptr || !layout->IsDataSetType()) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindVariable(name)) {
        return Result<int32>::Failure(ErrorCode::AlreadyExists);
    }

    const uint32 widened = halfColumns == PlumeHalfColumns::Float
                               ? static_cast<uint32>(layout->halfOffsets.Size())
                               : 0u;
    const uint32 floats = static_cast<uint32>(layout->floatOffsets.Size()) + widened;
    const uint32 ints = static_cast<uint32>(layout->int32Offsets.Size());
    const uint32 halves = static_cast<uint32>(layout->halfOffsets.Size()) - widened;
    if (floatCount_ + floats > MaxComponentsPerKind || int32Count_ + ints > MaxComponentsPerKind ||
        halfCount_ + halves > MaxComponentsPerKind) {
        return Result<int32>::Failure(ErrorCode::CapacityExceeded);
    }

    Entry entry(detail::PlumeAllocator());
    if (auto assigned = entry.name.TryAssign(name); !assigned) {
        return Result<int32>::Failure(assigned.Error());
    }

    entry.placement.type = type;
    entry.placement.floatStart = floatCount_;
    entry.placement.int32Start = int32Count_;
    entry.placement.halfStart = halfCount_;
    entry.placement.floatCount = floats;
    entry.placement.int32Count = ints;
    entry.placement.halfCount = halves;
    if (auto pushed = variables_.TryPushBack(Move(entry)); !pushed) {
        return Result<int32>::Failure(pushed.Error());
    }

    floatCount_ += floats;
    int32Count_ += ints;
    halfCount_ += halves;
    return Result<int32>::Success(static_cast<int32>(variables_.Size() - 1));
}

int32 PlumeDataSetLayout::VariableCount() const noexcept {
    return static_cast<int32>(variables_.Size());
}

PlumeDataSetVariable PlumeDataSetLayout::Variable(int32 index) const noexcept {
    const Entry& entry = variables_[static_cast<usize>(index)];
    PlumeDataSetVariable variable = entry.placement;
    variable.name = entry.name.View();
    return variable;
}

Result<int32> PlumeDataSetLayout::FindVariable(StringView name) const noexcept {
    for (usize index = 0; index < variables_.Size(); ++index) {
        if (EqualsIgnoringAsciiCase(variables_[index].name.View(), name)) {
            return Result<int32>::Success(static_cast<int32>(index));
        }
    }

    return Result<int32>::Failure(ErrorCode::NotFound);
}

uint32 PlumeDataSetLayout::FloatComponentCount() const noexcept {
    return floatCount_;
}

uint32 PlumeDataSetLayout::Int32ComponentCount() const noexcept {
    return int32Count_;
}

uint32 PlumeDataSetLayout::HalfComponentCount() const noexcept {
    return halfCount_;
}

void PlumeDataSetLayout::SetRequiresPersistentIds(bool value) noexcept {
    requiresPersistentIds_ = value;
}

bool PlumeDataSetLayout::RequiresPersistentIds() const noexcept {
    return requiresPersistentIds_;
}

void PlumeDataSetLayout::SetSimTarget(PlumeSimTarget value) noexcept {
    simTarget_ = value;
}

PlumeSimTarget PlumeDataSetLayout::SimTarget() const noexcept {
    return simTarget_;
}

} // namespace rocks
