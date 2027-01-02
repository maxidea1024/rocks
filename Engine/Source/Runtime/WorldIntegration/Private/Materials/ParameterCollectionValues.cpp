#include "ParameterCollectionValues.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialCollectionEntry.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <Platform/Memory.h>

// 파라미터 컬렉션의 World 값 계산이다(Docs/Design/MaterialSystem 9.8절).
namespace rocks {

namespace parameter_collection_values_file {

namespace {

constexpr uint32 NoEntry = NumericLimits<uint32>::Max();

bool SameBits(float left, float right) noexcept {
    return platform::BitCast<uint32>(left) == platform::BitCast<uint32>(right);
}

bool SameBits(const LinearColor& left, const LinearColor& right) noexcept {
    return SameBits(left.r, right.r) && SameBits(left.g, right.g) && SameBits(left.b, right.b) &&
           SameBits(left.a, right.a);
}

// component 성분이다(0–3).
float ComponentOf(const Vec4& vector, uint8 component) noexcept {
    switch (component) {
    case 0:
        return vector.x;
    case 1:
        return vector.y;
    case 2:
        return vector.z;
    default:
        return vector.w;
    }
}

void SetComponent(Vec4& vector, uint8 component, float value) noexcept {
    switch (component) {
    case 0:
        vector.x = value;
        break;
    case 1:
        vector.y = value;
        break;
    case 2:
        vector.z = value;
        break;
    default:
        vector.w = value;
        break;
    }
}

} // namespace

} // namespace parameter_collection_values_file

ParameterCollectionValues::ParameterCollectionValues(Allocator& allocator) noexcept
    : flat_(allocator), vectors_(allocator), parameters_(allocator), nextSame_(allocator),
      lookup_(allocator), scalarNames_(allocator), vectorNames_(allocator) {
}

Result<void> ParameterCollectionValues::Build(FlattenedParameterCollection&& flat) noexcept {
    flat_ = Move(flat);
    layout_ = material::MaterialCollectionSignature(flat_.entries.View(), flat_.vectors.Size());
    vectors_.Clear();
    parameters_.Clear();
    nextSame_.Clear();
    lookup_.Clear();
    scalarNames_.Clear();
    vectorNames_.Clear();
    if (auto copied = vectors_.TryAppend(flat_.vectors.View()); !copied) {
        return copied;
    }

    for (usize index = 0; index < flat_.entries.Size(); ++index) {
        if (auto added = nextSame_.TryPushBack(parameter_collection_values_file::NoEntry); !added) {
            return added;
        }

        const Name name = flat_.names[index];
        if (name.IsNone()) {
            continue;
        }

        const uint32 entry = static_cast<uint32>(index);
        const bool vector =
            flat_.entries[index].component == material::MaterialCollectionWholeVector;
        if (const uint32* const known = lookup_.Find(Key{name, vector})) {
            Parameter& parameter = parameters_[*known];
            nextSame_[index] = parameter.firstSame;
            parameter.firstSame = entry;
            // 항목은 깊은 base부터다. 단계가 더 가까우면 바꾸고, 한 컬렉션 안에서는 앞의 것이다.
            if (flat_.levels[index] > flat_.levels[parameter.entry]) {
                parameter.entry = entry;
            }

            continue;
        }

        Parameter parameter;
        parameter.name = name;
        parameter.vector = vector;
        parameter.entry = entry;
        parameter.firstSame = entry;
        auto stored = lookup_.Insert(Key{name, vector}, static_cast<uint32>(parameters_.Size()));
        if (!stored) {
            return Result<void>::Failure(stored.Error());
        }

        if (auto added = parameters_.TryPushBack(parameter); !added) {
            return added;
        }

        if (auto added = (vector ? vectorNames_ : scalarNames_).TryPushBack(name); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<uint32> ParameterCollectionValues::Find(Name name, bool vector) const noexcept {
    if (const uint32* const found = lookup_.Find(Key{name, vector})) {
        return Result<uint32>::Success(*found);
    }

    return Result<uint32>::Failure(lookup_.Find(Key{name, !vector}) != nullptr
                                       ? ErrorCode::TypeMismatch
                                       : ErrorCode::NotFound);
}

LinearColor ParameterCollectionValues::ReadFrom(Span<const Vec4> vectors,
                                                uint32 entry) const noexcept {
    const material::MaterialCollectionEntry& place = flat_.entries[entry];
    const Vec4& value = vectors[place.vector];
    if (place.component == material::MaterialCollectionWholeVector) {
        return LinearColor(value.x, value.y, value.z, value.w);
    }

    return LinearColor(parameter_collection_values_file::ComponentOf(value, place.component), 0.0f,
                       0.0f, 0.0f);
}

bool ParameterCollectionValues::Store(uint32 entry, const LinearColor& value) noexcept {
    if (parameter_collection_values_file::SameBits(ReadFrom(vectors_.View(), entry), value)) {
        return false;
    }

    const material::MaterialCollectionEntry& place = flat_.entries[entry];
    Vec4& vector = vectors_[place.vector];
    if (place.component == material::MaterialCollectionWholeVector) {
        vector = Vec4(value.r, value.g, value.b, value.a);
    } else {
        parameter_collection_values_file::SetComponent(vector, place.component, value.r);
    }

    return true;
}

LinearColor ParameterCollectionValues::Read(uint32 parameter) const noexcept {
    return ReadFrom(vectors_.View(), parameters_[parameter].entry);
}

bool ParameterCollectionValues::Write(uint32 parameter, const LinearColor& value) noexcept {
    Parameter& target = parameters_[parameter];
    target.assigned = true;
    // scalar의 쓰지 않는 성분을 비교에서 뺀다.
    const LinearColor wanted = target.vector ? value : LinearColor(value.r, 0.0f, 0.0f, 0.0f);
    bool readChanged = false;
    bool anyChanged = false;
    for (uint32 entry = target.firstSame; entry != parameter_collection_values_file::NoEntry;
         entry = nextSame_[entry]) {
        const bool stored = Store(entry, wanted);
        anyChanged = anyChanged || stored;
        readChanged = readChanged || (stored && entry == target.entry);
    }

    version_ += anyChanged ? 1u : 0u;
    return readChanged;
}

bool ParameterCollectionValues::Reset(uint32 parameter) noexcept {
    Parameter& target = parameters_[parameter];
    target.assigned = false;
    bool readChanged = false;
    bool anyChanged = false;
    for (uint32 entry = target.firstSame; entry != parameter_collection_values_file::NoEntry;
         entry = nextSame_[entry]) {
        // 같은 이름이어도 기본값은 항목마다 다르다.
        const bool stored = Store(entry, ReadFrom(flat_.vectors.View(), entry));
        anyChanged = anyChanged || stored;
        readChanged = readChanged || (stored && entry == target.entry);
    }

    version_ += anyChanged ? 1u : 0u;
    return readChanged;
}

bool ParameterCollectionValues::DiffersFromDefault(uint32 parameter) const noexcept {
    return !parameter_collection_values_file::SameBits(
        Read(parameter), ReadFrom(flat_.vectors.View(), parameters_[parameter].entry));
}

bool ParameterCollectionValues::SameAs(const ParameterCollectionValues& other) const noexcept {
    if (parameters_.Size() != other.parameters_.Size()) {
        return false;
    }

    for (usize index = 0; index < parameters_.Size(); ++index) {
        const Parameter& left = parameters_[index];
        const Parameter& right = other.parameters_[index];
        const uint32 at = static_cast<uint32>(index);
        if (left.name != right.name || left.vector != right.vector ||
            !parameter_collection_values_file::SameBits(Read(at), other.Read(at))) {
            return false;
        }
    }

    return true;
}

void ParameterCollectionValues::SwapNames(ParameterCollectionValues& other) noexcept {
    Array<Name> scalars = Move(scalarNames_);
    scalarNames_ = Move(other.scalarNames_);
    other.scalarNames_ = Move(scalars);
    Array<Name> vectors = Move(vectorNames_);
    vectorNames_ = Move(other.vectorNames_);
    other.vectorNames_ = Move(vectors);
}

} // namespace rocks
