#include "PlumeAllocator.h"
#include "PlumeLog.h"

#include <Core/Math/Float16.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/PlumeUserNamespace.h>

namespace rocks {

namespace {

uint32 AlignValueOffset(uint32 value, uint32 alignment) noexcept {
    return (value + alignment - 1) / alignment * alignment;
}

bool IsSlotClass(PlumeTypeClass typeClass) noexcept {
    return typeClass == PlumeTypeClass::Object || typeClass == PlumeTypeClass::DataPort;
}

// candidate가 "User." + name인가(ASCII 대소문자 무시).
bool IsUserRedirect(StringView candidate, StringView name) noexcept {
    if (candidate.ByteCount() != PlumeUserPrefix.ByteCount() + name.ByteCount()) {
        return false;
    }

    auto prefix = candidate.TryLeftBytes(PlumeUserPrefix.ByteCount());
    auto rest = candidate.TryRightBytes(name.ByteCount());
    return prefix && rest && EqualsIgnoringAsciiCase(prefix.Value(), PlumeUserPrefix) &&
           EqualsIgnoringAsciiCase(rest.Value(), name);
}

} // namespace

PlumeParameterStore::PlumeParameterStore(PlumeParameterStoreOptions options) noexcept
    : options_(options), parameters_(detail::PlumeAllocator()), values_(detail::PlumeAllocator()),
      objects_(detail::PlumeAllocator()), objectSpaces_(detail::PlumeAllocator()),
      ports_(detail::PlumeAllocator()), positions_(detail::PlumeAllocator()),
      bindings_(detail::PlumeAllocator()), sources_(detail::PlumeAllocator()) {
}

PlumeParameterStore::~PlumeParameterStore() noexcept {
    UnbindAll();
    while (!sources_.IsEmpty()) {
        sources_[sources_.Size() - 1]->Unbind(*this);
    }
}

Result<int32> PlumeParameterStore::AddParameter(StringView name, PlumeTypeId type) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (name.IsEmpty() || layout == nullptr || !layout->IsStoreType()) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Parameter& parameter : parameters_) {
        if (EqualsIgnoringAsciiCase(parameter.name.View(), name)) {
            return Result<int32>::Failure(ErrorCode::AlreadyExists);
        }
    }

    // 실패할 수 있는 확보를 먼저 끝내 상태가 반쯤 바뀌지 않게 한다.
    Parameter parameter(detail::PlumeAllocator());
    if (auto assigned = parameter.name.TryAssign(name); !assigned) {
        return Result<int32>::Failure(assigned.Error());
    }

    if (auto reserved = parameters_.TryEnsureCapacity(parameters_.Size() + 1); !reserved) {
        return Result<int32>::Failure(reserved.Error());
    }

    parameter.type = type;
    parameter.typeClass = layout->typeClass;
    const bool position = type == PlumeTypes::Position;
    Array<ObjectHandle>* slots = layout->typeClass == PlumeTypeClass::Object     ? &objects_
                                 : layout->typeClass == PlumeTypeClass::DataPort ? &ports_
                                                                                 : nullptr;
    if (slots != nullptr) {
        if (auto reserved = slots->TryEnsureCapacity(slots->Size() + 1); !reserved) {
            return Result<int32>::Failure(reserved.Error());
        }

        if (slots == &objects_) {
            if (auto reserved = objectSpaces_.TryEnsureCapacity(objectSpaces_.Size() + 1);
                !reserved) {
                return Result<int32>::Failure(reserved.Error());
            }
        }
    } else {
        const uint32 offset = AlignValueOffset(valueBytes_, layout->valueAlignment);
        const uint32 end = offset + layout->valueBytes;
        const usize words = (end + sizeof(uint64) - 1) / sizeof(uint64);
        if (words > values_.Size()) {
            const usize oldWords = values_.Size();
            if (auto resized = values_.TryResize(words); !resized) {
                return Result<int32>::Failure(resized.Error());
            }

            platform::MemoryZero(values_.Data() + oldWords, (words - oldWords) * sizeof(uint64));
        }

        if (position) {
            if (auto reserved = positions_.TryEnsureCapacity(positions_.Size() + 1); !reserved) {
                return Result<int32>::Failure(reserved.Error());
            }
        }

        parameter.offset = offset;
        parameter.bytes = layout->valueBytes;
        platform::MemoryZero(ValueData() + offset, layout->valueBytes);
        valueBytes_ = end;
    }

    if (slots != nullptr) {
        parameter.slot = static_cast<int32>(slots->Size());
        (void)slots->TryPushBack(ObjectHandle{});
        if (slots == &objects_) {
            (void)objectSpaces_.TryPushBack(PlumeObjectSpace::Asset);
        }
    } else if (position) {
        parameter.slot = static_cast<int32>(positions_.Size());
        (void)positions_.TryPushBack(Vec3d{});
    }

    const int32 index = static_cast<int32>(parameters_.Size());
    (void)parameters_.TryPushBack(Move(parameter));
    if (position) {
        RecomputePosition(index);
    }

    ++layoutVersion_;
    if (auto rebuilt = RebuildBindings(); !rebuilt) {
        return Result<int32>::Failure(rebuilt.Error());
    }

    return Result<int32>::Success(index);
}

Result<void> PlumeParameterStore::RemoveParameter(StringView name) noexcept {
    int32 removed = -1;
    for (usize index = 0; index < parameters_.Size(); ++index) {
        if (EqualsIgnoringAsciiCase(parameters_[index].name.View(), name)) {
            removed = static_cast<int32>(index);
            break;
        }
    }

    if (removed < 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto relaid = Relayout(removed); !relaid) {
        return relaid;
    }

    ++layoutVersion_;
    return RebuildBindings();
}

int32 PlumeParameterStore::Count() const noexcept {
    return static_cast<int32>(parameters_.Size());
}

Result<int32> PlumeParameterStore::FindIndex(StringView name) const noexcept {
    return Lookup(name);
}

StringView PlumeParameterStore::NameAt(int32 index) const noexcept {
    return parameters_[static_cast<usize>(index)].name.View();
}

PlumeTypeId PlumeParameterStore::TypeAt(int32 index) const noexcept {
    return parameters_[static_cast<usize>(index)].type;
}

Span<const uint8> PlumeParameterStore::ValueAt(int32 index) const noexcept {
    const Parameter& parameter = parameters_[static_cast<usize>(index)];
    if (IsSlotClass(parameter.typeClass)) {
        return Span<const uint8>();
    }

    return Span<const uint8>(ValueData() + parameter.offset, parameter.bytes);
}

ObjectHandle PlumeParameterStore::ObjectAt(int32 index) const noexcept {
    const Parameter& parameter = parameters_[static_cast<usize>(index)];
    if (parameter.typeClass != PlumeTypeClass::Object) {
        return ObjectHandle{};
    }

    return objects_[static_cast<usize>(parameter.slot)];
}

PlumeObjectSpace PlumeParameterStore::ObjectSpaceAt(int32 index) const noexcept {
    const Parameter& parameter = parameters_[static_cast<usize>(index)];
    if (parameter.typeClass != PlumeTypeClass::Object) {
        return PlumeObjectSpace::Asset;
    }

    return objectSpaces_[static_cast<usize>(parameter.slot)];
}

Result<void> PlumeParameterStore::SetValueAt(int32 index, Span<const uint8> bytes) noexcept {
    const Parameter& parameter = parameters_[static_cast<usize>(index)];
    if (IsSlotClass(parameter.typeClass) || parameter.type == PlumeTypes::Position) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (bytes.Size() != parameter.bytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::MemoryCopy(ValueData() + parameter.offset, bytes.Data(), bytes.Size());
    valuesDirty_ = true;
    return Result<void>::Success();
}

Result<void> PlumeParameterStore::SetFloat(StringView name, float value) noexcept {
    return WriteValue(name, PlumeTypes::Float, &value, sizeof(value));
}

Result<void> PlumeParameterStore::SetHalf(StringView name, float value) noexcept {
    const uint16 bits = Float16::FromFloat(value).bits;
    return WriteValue(name, PlumeTypes::Half, &bits, sizeof(bits));
}

Result<void> PlumeParameterStore::SetInt(StringView name, int32 value) noexcept {
    return WriteValue(name, PlumeTypes::Int, &value, sizeof(value));
}

Result<void> PlumeParameterStore::SetBool(StringView name, bool value) noexcept {
    const int32 bits = value ? -1 : 0;
    return WriteValue(name, PlumeTypes::Bool, &bits, sizeof(bits));
}

Result<void> PlumeParameterStore::SetVec2(StringView name, const Vec2& value) noexcept {
    const float components[] = {value.x, value.y};
    return WriteValue(name, PlumeTypes::Vec2, components, sizeof(components));
}

Result<void> PlumeParameterStore::SetVec3(StringView name, const Vec3& value) noexcept {
    const float components[] = {value.x, value.y, value.z};
    return WriteValue(name, PlumeTypes::Vec3, components, sizeof(components));
}

Result<void> PlumeParameterStore::SetVec4(StringView name, const Vec4& value) noexcept {
    const float components[] = {value.x, value.y, value.z, value.w};
    return WriteValue(name, PlumeTypes::Vec4, components, sizeof(components));
}

Result<void> PlumeParameterStore::SetColor(StringView name, const LinearColor& value) noexcept {
    const float components[] = {value.r, value.g, value.b, value.a};
    return WriteValue(name, PlumeTypes::Color, components, sizeof(components));
}

Result<void> PlumeParameterStore::SetQuat(StringView name, const Quat& value) noexcept {
    const float components[] = {value.x, value.y, value.z, value.w};
    return WriteValue(name, PlumeTypes::Quat, components, sizeof(components));
}

Result<void> PlumeParameterStore::SetMatrix(StringView name, const Mat4& value) noexcept {
    return WriteValue(name, PlumeTypes::Matrix, value.m, sizeof(value.m));
}

Result<void> PlumeParameterStore::SetPosition(StringView name, const Vec3d& value) noexcept {
    auto index = LookupChecked(name, PlumeTypes::Position, "SetPosition");
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    positions_[static_cast<usize>(parameters_[static_cast<usize>(index.Value())].slot)] = value;
    RecomputePosition(index.Value());
    valuesDirty_ = true;
    positionsDirty_ = true;
    return Result<void>::Success();
}

Result<void> PlumeParameterStore::SetDouble(StringView name, double value) noexcept {
    return WriteValue(name, PlumeTypes::Double, &value, sizeof(value));
}

Result<void> PlumeParameterStore::SetObject(StringView name, ObjectHandle value,
                                            PlumeObjectSpace space) noexcept {
    auto index = LookupClass(name, PlumeTypeClass::Object, "SetObject");
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const Parameter& parameter = parameters_[static_cast<usize>(index.Value())];
    if (space == PlumeObjectSpace::World && parameter.type != PlumeTypes::Object) {
        // World 값은 object 타입에만 들어간다(렌더러가 읽는 메시·머티리얼 타입은 에셋 값만 —
        // PUD315).
        Log::Warning(LogPlume,
                     "SetObject: parameter {Name} is {Actual} and cannot hold a World object", name,
                     PlumeTypeRegistry::Name(parameter.type));
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const usize slot = static_cast<usize>(parameter.slot);
    objects_[slot] = value;
    objectSpaces_[slot] = space;
    objectsDirty_ = true;
    return Result<void>::Success();
}

Result<void> PlumeParameterStore::SetPort(StringView name, ObjectHandle value) noexcept {
    auto index = LookupClass(name, PlumeTypeClass::DataPort, "SetPort");
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    ports_[static_cast<usize>(parameters_[static_cast<usize>(index.Value())].slot)] = value;
    portsDirty_ = true;
    return Result<void>::Success();
}

Result<void> PlumeParameterStore::SetValue(StringView name, PlumeTypeId type,
                                           Span<const uint8> bytes) noexcept {
    return WriteValue(name, type, bytes.Data(), bytes.Size());
}

Result<float> PlumeParameterStore::GetFloat(StringView name) const noexcept {
    float value = 0.0f;
    if (auto read = ReadValue(name, PlumeTypes::Float, &value, sizeof(value)); !read) {
        return Result<float>::Failure(read.Error());
    }

    return Result<float>::Success(value);
}

Result<float> PlumeParameterStore::GetHalf(StringView name) const noexcept {
    uint16 bits = 0;
    if (auto read = ReadValue(name, PlumeTypes::Half, &bits, sizeof(bits)); !read) {
        return Result<float>::Failure(read.Error());
    }

    return Result<float>::Success(Float16::FromBits(bits).ToFloat());
}

Result<int32> PlumeParameterStore::GetInt(StringView name) const noexcept {
    int32 value = 0;
    if (auto read = ReadValue(name, PlumeTypes::Int, &value, sizeof(value)); !read) {
        return Result<int32>::Failure(read.Error());
    }

    return Result<int32>::Success(value);
}

Result<bool> PlumeParameterStore::GetBool(StringView name) const noexcept {
    int32 value = 0;
    if (auto read = ReadValue(name, PlumeTypes::Bool, &value, sizeof(value)); !read) {
        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(value != 0);
}

Result<Vec2> PlumeParameterStore::GetVec2(StringView name) const noexcept {
    float components[2] = {};
    if (auto read = ReadValue(name, PlumeTypes::Vec2, components, sizeof(components)); !read) {
        return Result<Vec2>::Failure(read.Error());
    }

    return Result<Vec2>::Success(Vec2(components[0], components[1]));
}

Result<Vec3> PlumeParameterStore::GetVec3(StringView name) const noexcept {
    float components[3] = {};
    if (auto read = ReadValue(name, PlumeTypes::Vec3, components, sizeof(components)); !read) {
        return Result<Vec3>::Failure(read.Error());
    }

    return Result<Vec3>::Success(Vec3(components[0], components[1], components[2]));
}

Result<Vec4> PlumeParameterStore::GetVec4(StringView name) const noexcept {
    float components[4] = {};
    if (auto read = ReadValue(name, PlumeTypes::Vec4, components, sizeof(components)); !read) {
        return Result<Vec4>::Failure(read.Error());
    }

    return Result<Vec4>::Success(Vec4(components[0], components[1], components[2], components[3]));
}

Result<LinearColor> PlumeParameterStore::GetColor(StringView name) const noexcept {
    float components[4] = {};
    if (auto read = ReadValue(name, PlumeTypes::Color, components, sizeof(components)); !read) {
        return Result<LinearColor>::Failure(read.Error());
    }

    return Result<LinearColor>::Success(
        LinearColor(components[0], components[1], components[2], components[3]));
}

Result<Quat> PlumeParameterStore::GetQuat(StringView name) const noexcept {
    float components[4] = {};
    if (auto read = ReadValue(name, PlumeTypes::Quat, components, sizeof(components)); !read) {
        return Result<Quat>::Failure(read.Error());
    }

    Quat value;
    value.x = components[0];
    value.y = components[1];
    value.z = components[2];
    value.w = components[3];
    return Result<Quat>::Success(value);
}

Result<Mat4> PlumeParameterStore::GetMatrix(StringView name) const noexcept {
    Mat4 value;
    if (auto read = ReadValue(name, PlumeTypes::Matrix, value.m, sizeof(value.m)); !read) {
        return Result<Mat4>::Failure(read.Error());
    }

    return Result<Mat4>::Success(value);
}

Result<Vec3d> PlumeParameterStore::GetPosition(StringView name) const noexcept {
    auto index = LookupChecked(name, PlumeTypes::Position, "GetPosition");
    if (!index) {
        return Result<Vec3d>::Failure(index.Error());
    }

    return Result<Vec3d>::Success(
        positions_[static_cast<usize>(parameters_[static_cast<usize>(index.Value())].slot)]);
}

Result<double> PlumeParameterStore::GetDouble(StringView name) const noexcept {
    double value = 0.0;
    if (auto read = ReadValue(name, PlumeTypes::Double, &value, sizeof(value)); !read) {
        return Result<double>::Failure(read.Error());
    }

    return Result<double>::Success(value);
}

Result<ObjectHandle> PlumeParameterStore::GetObject(StringView name) const noexcept {
    auto index = LookupClass(name, PlumeTypeClass::Object, "GetObject");
    if (!index) {
        return Result<ObjectHandle>::Failure(index.Error());
    }

    return Result<ObjectHandle>::Success(
        objects_[static_cast<usize>(parameters_[static_cast<usize>(index.Value())].slot)]);
}

Result<PlumeObjectSpace> PlumeParameterStore::GetObjectSpace(StringView name) const noexcept {
    auto index = LookupClass(name, PlumeTypeClass::Object, "GetObjectSpace");
    if (!index) {
        return Result<PlumeObjectSpace>::Failure(index.Error());
    }

    return Result<PlumeObjectSpace>::Success(
        objectSpaces_[static_cast<usize>(parameters_[static_cast<usize>(index.Value())].slot)]);
}

Result<ObjectHandle> PlumeParameterStore::GetPort(StringView name) const noexcept {
    auto index = LookupClass(name, PlumeTypeClass::DataPort, "GetPort");
    if (!index) {
        return Result<ObjectHandle>::Failure(index.Error());
    }

    return Result<ObjectHandle>::Success(
        ports_[static_cast<usize>(parameters_[static_cast<usize>(index.Value())].slot)]);
}

Result<void> PlumeParameterStore::GetValue(StringView name, PlumeTypeId type,
                                           Span<uint8> out) const noexcept {
    return ReadValue(name, type, out.Data(), out.Size());
}

void PlumeParameterStore::SetLwcTileOrigin(const Vec3d& origin) noexcept {
    tileOrigin_ = origin;
    for (usize index = 0; index < parameters_.Size(); ++index) {
        if (parameters_[index].type == PlumeTypes::Position) {
            RecomputePosition(static_cast<int32>(index));
            valuesDirty_ = true;
        }
    }
}

Vec3d PlumeParameterStore::LwcTileOrigin() const noexcept {
    return tileOrigin_;
}

bool PlumeParameterStore::ValuesDirty() const noexcept {
    return valuesDirty_;
}

bool PlumeParameterStore::ObjectsDirty() const noexcept {
    return objectsDirty_;
}

bool PlumeParameterStore::PortsDirty() const noexcept {
    return portsDirty_;
}

bool PlumeParameterStore::PositionsDirty() const noexcept {
    return positionsDirty_;
}

uint32 PlumeParameterStore::LayoutVersion() const noexcept {
    return layoutVersion_;
}

Result<void> PlumeParameterStore::Bind(PlumeParameterStore& destination) noexcept {
    if (&destination == this) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (Binding& binding : bindings_) {
        if (binding.destination == &destination) {
            if (auto built = BuildBinding(binding); !built) {
                return built;
            }

            CopyAll(binding);
            return Result<void>::Success();
        }
    }

    if (auto reserved = bindings_.TryEnsureCapacity(bindings_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = destination.sources_.TryEnsureCapacity(destination.sources_.Size() + 1);
        !reserved) {
        return reserved;
    }

    Binding binding(detail::PlumeAllocator());
    binding.destination = &destination;
    if (auto built = BuildBinding(binding); !built) {
        return built;
    }

    CopyAll(binding);
    (void)bindings_.TryPushBack(Move(binding));
    (void)destination.sources_.TryPushBack(this);
    return Result<void>::Success();
}

void PlumeParameterStore::Unbind(PlumeParameterStore& destination) noexcept {
    for (usize index = 0; index < bindings_.Size(); ++index) {
        if (bindings_[index].destination == &destination) {
            (void)bindings_.TryRemoveAt(index);
            destination.RemoveSource(*this);
            return;
        }
    }
}

void PlumeParameterStore::UnbindAll() noexcept {
    while (!bindings_.IsEmpty()) {
        Unbind(*bindings_[bindings_.Size() - 1].destination);
    }
}

int32 PlumeParameterStore::BindingCount() const noexcept {
    return static_cast<int32>(bindings_.Size());
}

int32 PlumeParameterStore::SourceCount() const noexcept {
    return static_cast<int32>(sources_.Size());
}

void PlumeParameterStore::Tick() noexcept {
    if (!valuesDirty_ && !objectsDirty_ && !portsDirty_ && !positionsDirty_) {
        return;
    }

    for (const Binding& binding : bindings_) {
        CopyDirty(binding);
    }

    valuesDirty_ = false;
    objectsDirty_ = false;
    portsDirty_ = false;
    positionsDirty_ = false;
}

Result<int32> PlumeParameterStore::Lookup(StringView name) const noexcept {
    for (usize index = 0; index < parameters_.Size(); ++index) {
        if (EqualsIgnoringAsciiCase(parameters_[index].name.View(), name)) {
            return Result<int32>::Success(static_cast<int32>(index));
        }
    }

    if (options_.userRedirection) {
        for (usize index = 0; index < parameters_.Size(); ++index) {
            if (IsUserRedirect(parameters_[index].name.View(), name)) {
                return Result<int32>::Success(static_cast<int32>(index));
            }
        }
    }

    return Result<int32>::Failure(ErrorCode::NotFound);
}

Result<int32> PlumeParameterStore::LookupChecked(StringView name, PlumeTypeId type,
                                                 const char* operation) const noexcept {
    auto index = Lookup(name);
    if (!index) {
        Log::Warning(LogPlume, "{Operation}: parameter {Name} not found", operation, name);
        return index;
    }

    const PlumeTypeId actual = parameters_[static_cast<usize>(index.Value())].type;
    if (actual != type) {
        Log::Warning(LogPlume, "{Operation}: parameter {Name} is {Actual}, not {Requested}",
                     operation, name, PlumeTypeRegistry::Name(actual),
                     PlumeTypeRegistry::Name(type));
        return Result<int32>::Failure(ErrorCode::TypeMismatch);
    }

    return index;
}

Result<int32> PlumeParameterStore::LookupClass(StringView name, PlumeTypeClass typeClass,
                                               const char* operation) const noexcept {
    auto index = Lookup(name);
    if (!index) {
        Log::Warning(LogPlume, "{Operation}: parameter {Name} not found", operation, name);
        return index;
    }

    const Parameter& parameter = parameters_[static_cast<usize>(index.Value())];
    if (parameter.typeClass != typeClass) {
        Log::Warning(LogPlume, "{Operation}: parameter {Name} is {Actual}", operation, name,
                     PlumeTypeRegistry::Name(parameter.type));
        return Result<int32>::Failure(ErrorCode::TypeMismatch);
    }

    return index;
}

Result<void> PlumeParameterStore::WriteValue(StringView name, PlumeTypeId type, const void* bytes,
                                             usize size) noexcept {
    auto index = LookupChecked(name, type, "Set");
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const Parameter& parameter = parameters_[static_cast<usize>(index.Value())];
    if (IsSlotClass(parameter.typeClass) || parameter.type == PlumeTypes::Position) {
        Log::Warning(LogPlume, "Set: parameter {Name} needs its own setter", name);
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (size != parameter.bytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::MemoryCopy(ValueData() + parameter.offset, bytes, size);
    valuesDirty_ = true;
    return Result<void>::Success();
}

Result<void> PlumeParameterStore::ReadValue(StringView name, PlumeTypeId type, void* bytes,
                                            usize size) const noexcept {
    auto index = LookupChecked(name, type, "Get");
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const Parameter& parameter = parameters_[static_cast<usize>(index.Value())];
    if (IsSlotClass(parameter.typeClass)) {
        Log::Warning(LogPlume, "Get: parameter {Name} needs its own getter", name);
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (size != parameter.bytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::MemoryCopy(bytes, ValueData() + parameter.offset, size);
    return Result<void>::Success();
}

// 할당 없이 제자리에서 다시 놓는다. 같은 규칙으로 앞에서부터 놓으므로 새 offset은 옛 offset보다
// 크지 않아 앞에서부터 옮기면 아직 옮기지 않은 값을 덮지 않는다.
Result<void> PlumeParameterStore::Relayout(int32 removedIndex) noexcept {
    const Parameter& removed = parameters_[static_cast<usize>(removedIndex)];
    const PlumeTypeClass removedClass = removed.typeClass;
    const bool removedPosition = removed.type == PlumeTypes::Position;
    const int32 removedSlot = removed.slot;
    if (auto erased = parameters_.TryRemoveAt(static_cast<usize>(removedIndex)); !erased) {
        return erased;
    }

    if (removedClass == PlumeTypeClass::Object) {
        (void)objects_.TryRemoveAt(static_cast<usize>(removedSlot));
        (void)objectSpaces_.TryRemoveAt(static_cast<usize>(removedSlot));
    } else if (removedClass == PlumeTypeClass::DataPort) {
        (void)ports_.TryRemoveAt(static_cast<usize>(removedSlot));
    } else if (removedPosition) {
        (void)positions_.TryRemoveAt(static_cast<usize>(removedSlot));
    }

    uint32 cursor = 0;
    for (Parameter& parameter : parameters_) {
        // 지운 매개변수와 같은 slot 배열(객체·포트·position)을 쓰는 뒤 매개변수만 slot이 당겨진다.
        const bool sameSlotKind = IsSlotClass(removedClass) ? parameter.typeClass == removedClass
                                  : removedPosition         ? parameter.type == PlumeTypes::Position
                                                            : false;
        if (sameSlotKind && parameter.slot > removedSlot) {
            --parameter.slot;
        }

        if (IsSlotClass(parameter.typeClass)) {
            continue;
        }

        const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(parameter.type);
        const uint32 offset = AlignValueOffset(cursor, layout->valueAlignment);
        if (offset != parameter.offset) {
            platform::MemoryMove(ValueData() + offset, ValueData() + parameter.offset,
                                 parameter.bytes);
            parameter.offset = offset;
        }

        cursor = offset + parameter.bytes;
    }

    valueBytes_ = cursor;
    return Result<void>::Success();
}

// 결합을 하나라도 옛 offset으로 남기지 않게 모두 다시 만든다. 다시 만들다 실패한 결합은 그때까지
// 넣은 쌍(새 layout 기준이라 유효하다)만 옮기는 불완전한 결합이 되고, Error 로그와 첫 오류를
// 돌려준다.
Result<void> PlumeParameterStore::RebuildBindings() noexcept {
    ErrorCode firstError = ErrorCode::None;
    const auto rebuild = [&firstError](PlumeParameterStore& source, Binding& binding) noexcept {
        if (auto built = source.BuildBinding(binding); !built) {
            Log::Error(LogPlume,
                       "Parameter store binding is incomplete after a layout change ({Error})",
                       ErrorCodeName(built.Error()));
            if (firstError == ErrorCode::None) {
                firstError = built.Error();
            }
        }

        source.CopyAll(binding);
    };
    for (Binding& binding : bindings_) {
        rebuild(*this, binding);
    }

    for (PlumeParameterStore* source : sources_) {
        for (Binding& binding : source->bindings_) {
            if (binding.destination == this) {
                rebuild(*source, binding);
            }
        }
    }

    return firstError == ErrorCode::None ? Result<void>::Success()
                                         : Result<void>::Failure(firstError);
}

Result<void> PlumeParameterStore::BuildBinding(Binding& binding) noexcept {
    binding.values.Clear();
    binding.objects.Clear();
    binding.ports.Clear();
    binding.positions.Clear();
    const PlumeParameterStore& destination = *binding.destination;
    for (const Parameter& parameter : parameters_) {
        for (usize target = 0; target < destination.parameters_.Size(); ++target) {
            const Parameter& other = destination.parameters_[target];
            if (other.type != parameter.type ||
                !EqualsIgnoringAsciiCase(other.name.View(), parameter.name.View())) {
                continue;
            }

            Result<void> pushed = Result<void>::Success();
            if (parameter.typeClass == PlumeTypeClass::Object) {
                pushed = binding.objects.TryPushBack({parameter.slot, other.slot});
            } else if (parameter.typeClass == PlumeTypeClass::DataPort) {
                pushed = binding.ports.TryPushBack({parameter.slot, other.slot});
            } else if (parameter.type == PlumeTypes::Position) {
                pushed =
                    binding.positions.TryPushBack({parameter.slot, static_cast<int32>(target)});
            } else {
                pushed =
                    binding.values.TryPushBack({parameter.offset, other.offset, parameter.bytes});
            }

            if (!pushed) {
                return pushed;
            }

            break;
        }
    }

    return Result<void>::Success();
}

void PlumeParameterStore::CopyAll(const Binding& binding) noexcept {
    PlumeParameterStore& destination = *binding.destination;
    for (const ValueCopy& copy : binding.values) {
        platform::MemoryCopy(destination.ValueData() + copy.destination, ValueData() + copy.source,
                             copy.bytes);
    }

    for (const SlotCopy& copy : binding.objects) {
        destination.objects_[static_cast<usize>(copy.destination)] =
            objects_[static_cast<usize>(copy.source)];
        destination.objectSpaces_[static_cast<usize>(copy.destination)] =
            objectSpaces_[static_cast<usize>(copy.source)];
    }

    for (const SlotCopy& copy : binding.ports) {
        destination.ports_[static_cast<usize>(copy.destination)] =
            ports_[static_cast<usize>(copy.source)];
    }

    for (const SlotCopy& copy : binding.positions) {
        const Parameter& target = destination.parameters_[static_cast<usize>(copy.destination)];
        destination.positions_[static_cast<usize>(target.slot)] =
            positions_[static_cast<usize>(copy.source)];
        destination.RecomputePosition(copy.destination);
    }

    destination.valuesDirty_ =
        destination.valuesDirty_ || !binding.values.IsEmpty() || !binding.positions.IsEmpty();
    destination.objectsDirty_ = destination.objectsDirty_ || !binding.objects.IsEmpty();
    destination.portsDirty_ = destination.portsDirty_ || !binding.ports.IsEmpty();
    destination.positionsDirty_ = destination.positionsDirty_ || !binding.positions.IsEmpty();
}

void PlumeParameterStore::CopyDirty(const Binding& binding) noexcept {
    PlumeParameterStore& destination = *binding.destination;
    if (valuesDirty_ && !binding.values.IsEmpty()) {
        for (const ValueCopy& copy : binding.values) {
            platform::MemoryCopy(destination.ValueData() + copy.destination,
                                 ValueData() + copy.source, copy.bytes);
        }

        destination.valuesDirty_ = true;
    }

    if (objectsDirty_ && !binding.objects.IsEmpty()) {
        for (const SlotCopy& copy : binding.objects) {
            destination.objects_[static_cast<usize>(copy.destination)] =
                objects_[static_cast<usize>(copy.source)];
            destination.objectSpaces_[static_cast<usize>(copy.destination)] =
                objectSpaces_[static_cast<usize>(copy.source)];
        }

        destination.objectsDirty_ = true;
    }

    if (portsDirty_ && !binding.ports.IsEmpty()) {
        for (const SlotCopy& copy : binding.ports) {
            destination.ports_[static_cast<usize>(copy.destination)] =
                ports_[static_cast<usize>(copy.source)];
        }

        destination.portsDirty_ = true;
    }

    if (positionsDirty_ && !binding.positions.IsEmpty()) {
        for (const SlotCopy& copy : binding.positions) {
            const Parameter& target = destination.parameters_[static_cast<usize>(copy.destination)];
            destination.positions_[static_cast<usize>(target.slot)] =
                positions_[static_cast<usize>(copy.source)];
            destination.RecomputePosition(copy.destination);
        }

        destination.positionsDirty_ = true;
        destination.valuesDirty_ = true;
    }
}

void PlumeParameterStore::RecomputePosition(int32 index) noexcept {
    const Parameter& parameter = parameters_[static_cast<usize>(index)];
    const Vec3d& source = positions_[static_cast<usize>(parameter.slot)];
    const float relative[] = {static_cast<float>(source.x - tileOrigin_.x),
                              static_cast<float>(source.y - tileOrigin_.y),
                              static_cast<float>(source.z - tileOrigin_.z)};
    platform::MemoryCopy(ValueData() + parameter.offset, relative, sizeof(relative));
}

void PlumeParameterStore::RemoveSource(PlumeParameterStore& source) noexcept {
    for (usize index = 0; index < sources_.Size(); ++index) {
        if (sources_[index] == &source) {
            (void)sources_.TryRemoveAt(index);
            return;
        }
    }
}

uint8* PlumeParameterStore::ValueData() noexcept {
    return reinterpret_cast<uint8*>(values_.Data());
}

const uint8* PlumeParameterStore::ValueData() const noexcept {
    return reinterpret_cast<const uint8*>(values_.Data());
}

} // namespace rocks
