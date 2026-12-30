#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/VmSession.h>
#include "ScriptClasses.h"

// 읽은 값을 `@edit(Min, Max)` 범위 안으로 고친다(Docs/Design/SaveGame.ko.md SV-D20).
namespace rocks {

namespace {

constexpr LogCategory LogScriptEditRanges{"ScriptEditRanges"};

// float32 필드의 경계다. VM은 float32 값을 float로 반올림한 double로 쥔다.
double EditBound(uint64 raw, ValueKind kind) noexcept {
    const double value = platform::BitCast<double>(raw);
    if (kind != ValueKind::Float32) {
        return value;
    }

    // FLT_MAX를 넘는 경계의 float 변환은 정의되지 않는다(반올림 결과는 FLT_MAX다).
    const double limit = static_cast<double>(NumericLimits<float>::Max());
    return value > limit    ? limit
           : value < -limit ? -limit
                            : static_cast<double>(static_cast<float>(value));
}

// value를 [min, max] 안으로 고친다. 고쳤으면 참이다.
template <class T>
bool ClampTo(T& value, bool hasMin, T min, bool hasMax, T max) noexcept {
    if (hasMin && value < min) {
        value = min;
        return true;
    }

    if (hasMax && value > max) {
        value = max;
        return true;
    }

    return false;
}

bool ClampSlot(const sparks::BytecodeEditRange& range, ValueKind kind, uint64& slot) noexcept {
    const bool hasMin = (range.flags & sparks::BytecodeEditMinSet) != 0;
    const bool hasMax = (range.flags & sparks::BytecodeEditMaxSet) != 0;
    switch (range.kind) {
    case sparks::BytecodeEditNumberKind::Int: {
        int64 value = static_cast<int64>(slot);
        const bool changed = ClampTo(value, hasMin, static_cast<int64>(range.min), hasMax,
                                     static_cast<int64>(range.max));
        slot = static_cast<uint64>(value);
        return changed;
    }
    case sparks::BytecodeEditNumberKind::UInt:
        return ClampTo(slot, hasMin, range.min, hasMax, range.max);
    case sparks::BytecodeEditNumberKind::Float: {
        double value = platform::BitCast<double>(slot);
        const double min = EditBound(range.min, kind);
        const double max = EditBound(range.max, kind);
        const bool changed = ClampTo(value, hasMin, min, hasMax, max);
        slot = platform::BitCast<uint64>(value);
        return changed;
    }
    case sparks::BytecodeEditNumberKind::Count:
        break;
    }

    return false;
}

} // namespace

Result<void> ScriptRuntime::ClampEditRanges(ObjectHandle object) noexcept {
    auto handle = host_.ToVm(object);
    if (!handle) {
        return Result<void>::Failure(handle.Error());
    }

    const InstanceState* const state = instances_.Find(handle.Value());
    const uint32 instance = session_.Find(handle.Value());
    if (state == nullptr || instance == sparks::NoBytecodeIndex) {
        return Result<void>::Success();
    }

    const sparks::VmInstanceStorage storage = session_.InstanceStorage(instance);
    constexpr uint32 ScalarBank = static_cast<uint32>(sparks::BytecodeBank::Scalar);
    uint32 clamped = 0;
    StringView first;
    for (const detail::ScriptClassRecord* record = state->record; record != nullptr;
         record = record->base) {
        const sparks::BytecodeModule& module = record->module->Module();
        const sparks::BytecodeClass& declared = module.classes[record->classIndex];
        for (const sparks::BytecodeEditRange& range : module.editRanges) {
            if (range.owner != sparks::BytecodeEditOwner::ClassField ||
                range.field < declared.firstField ||
                range.field - declared.firstField >= declared.fieldCount) {
                continue;
            }

            const sparks::BytecodeStableId& id = module.classFields[range.field].id;
            for (const UniquePtr<detail::ScriptFieldRecord>& field : record->scriptFields) {
                if (field->id != Guid{id.high, id.low} || field->location.bank != ScalarBank ||
                    field->location.at >= storage.scalars.Size() ||
                    !ClampSlot(range, field->kind, storage.scalars[field->location.at])) {
                    continue;
                }

                session_.MarkHostWrite(instance, ScalarBank, field->location.at, 1);
                first = clamped == 0 ? field->name : first;
                ++clamped;
            }
        }
    }

    if (clamped != 0) {
        Log::Warning(LogScriptEditRanges,
                     "{Count} loaded values of {Class} were outside their '@edit' range and were "
                     "moved to its nearest end (first field: {Field})",
                     clamped, state->record->name.View(), first);
    }

    return Result<void>::Success();
}

} // namespace rocks
