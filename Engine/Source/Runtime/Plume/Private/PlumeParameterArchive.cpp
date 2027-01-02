#include <Plume/PlumeParameterArchive.h>

#include "PlumeLog.h"

#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Plume/PlumeObjectSpace.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeStoredParameterCheck.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

namespace {

constexpr usize ArchivePositionComponents = 3;
constexpr usize ArchivePositionBytes = ArchivePositionComponents * sizeof(double);
// 저장소의 bool 표현이다(PlumeParameterStore::SetBool — 참은 모든 bit).
constexpr int32 ArchiveBoolTrue = -1;
constexpr int32 ArchiveBoolFalse = 0;

bool IsArchiveObjectClass(PlumeTypeClass typeClass) noexcept {
    return typeClass == PlumeTypeClass::Object || typeClass == PlumeTypeClass::DataPort;
}

// 저장 값 byte 수다(position은 원값 double 3개).
usize ArchiveValueBytes(PlumeTypeId type, const PlumeTypeLayout& layout) noexcept {
    if (type == PlumeTypes::Position) {
        return ArchivePositionBytes;
    }

    return IsArchiveObjectClass(layout.typeClass) ? 0 : layout.valueBytes;
}

Vec3d ReadArchivePosition(Span<const uint8> bytes) noexcept {
    double components[ArchivePositionComponents] = {};
    platform::MemoryCopy(components, bytes.Data(), ArchivePositionBytes);
    return Vec3d(components[0], components[1], components[2]);
}

void WriteArchivePosition(const Vec3d& value, Array<uint8>& out) noexcept {
    const double components[ArchivePositionComponents] = {value.x, value.y, value.z};
    platform::MemoryCopy(out.Data(), components, ArchivePositionBytes);
}

int32 ReadArchiveInt(Span<const uint8> bytes) noexcept {
    int32 value = 0;
    platform::MemoryCopy(&value, bytes.Data(), sizeof(value));
    return value;
}

Result<void> AppendArchiveParameter(const PlumeParameterStore& store, int32 index, NamePool& names,
                                    Array<PlumeStoredParameter>& parameters,
                                    Array<ObjectHandle>& objects) noexcept {
    const StringView name = store.NameAt(index);
    const PlumeTypeId type = store.TypeAt(index);
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    auto internedName = names.TryIntern(name);
    if (!internedName) {
        return Result<void>::Failure(internedName.Error());
    }

    auto internedType = names.TryIntern(PlumeTypeRegistry::Name(type));
    if (!internedType) {
        return Result<void>::Failure(internedType.Error());
    }

    auto stored = parameters.TryEmplaceBack(parameters.GetAllocator());
    if (!stored) {
        return Result<void>::Failure(stored.Error());
    }

    PlumeStoredParameter& entry = *stored.Value();
    entry.name = internedName.Value();
    entry.type = internedType.Value();
    if (layout->typeClass == PlumeTypeClass::Object) {
        // World 값은 World Registry handle이라 저장할 수 없다(에셋 참조가 아니다 — PUD314).
        if (store.ObjectSpaceAt(index) == PlumeObjectSpace::World) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return objects.TryPushBack(store.GetObject(name).Value());
    }

    if (layout->typeClass == PlumeTypeClass::DataPort) {
        return objects.TryPushBack(store.GetPort(name).Value());
    }

    if (auto sized = entry.value.TryResize(ArchiveValueBytes(type, *layout)); !sized) {
        return sized;
    }

    if (type == PlumeTypes::Position) {
        WriteArchivePosition(store.GetPosition(name).Value(), entry.value);
        return Result<void>::Success();
    }

    const Span<const uint8> value = store.ValueAt(index);
    platform::MemoryCopy(entry.value.Data(), value.Data(), value.Size());
    return Result<void>::Success();
}

// 매개변수 하나를 저장 형식에 덧붙이고, 실패하면 매개변수 이름과 원인을 로그로 남긴다.
Result<void> SaveArchiveParameter(const PlumeParameterStore& store, int32 index, NamePool& names,
                                  Array<PlumeStoredParameter>& parameters,
                                  Array<ObjectHandle>& objects) noexcept {
    auto saved = AppendArchiveParameter(store, index, names, parameters, objects);
    if (!saved) {
        Log::Error(LogPlume, "Parameter {Name} could not be saved ({Error})", store.NameAt(index),
                   ErrorCodeName(saved.Error()));
    }

    return saved;
}

// 저장 매개변수 하나의 이름·타입 원문을 붙드는 lease 쌍이다.
struct PlumeArchiveTexts {
    NameLease name;
    NameLease type;
};

Result<PlumeArchiveTexts> AcquireArchiveTexts(const PlumeStoredParameter& stored,
                                              NamePool& names) noexcept {
    auto name = names.Acquire(stored.name);
    if (!name) {
        Log::Error(LogPlume, "Stored parameter name could not be read from the name pool ({Error})",
                   ErrorCodeName(name.Error()));
        return Result<PlumeArchiveTexts>::Failure(name.Error());
    }

    auto type = names.Acquire(stored.type);
    if (!type) {
        Log::Error(
            LogPlume,
            "Stored parameter {Name} type name could not be read from the name pool ({Error})",
            name.Value().View(), ErrorCodeName(type.Error()));
        return Result<PlumeArchiveTexts>::Failure(type.Error());
    }

    PlumeArchiveTexts texts;
    texts.name = Move(name.Value());
    texts.type = Move(type.Value());
    return Result<PlumeArchiveTexts>::Success(Move(texts));
}

// bool·enum 값이 타입의 값인지 본다(struct 성분은 보지 않는다 — 4.11.2절).
Result<void> CheckArchiveValue(const PlumeStoredParameter& stored, StringView name,
                               PlumeTypeId type, const PlumeTypeLayout& layout) noexcept {
    if (type == PlumeTypes::Bool) {
        const int32 value = ReadArchiveInt(stored.value.View());
        if (value != ArchiveBoolTrue && value != ArchiveBoolFalse) {
            Log::Error(LogPlume, "Stored parameter {Name} has bool bits {Value}, expected 0 or -1",
                       name, value);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        return Result<void>::Success();
    }

    if (layout.typeClass != PlumeTypeClass::Enum) {
        return Result<void>::Success();
    }

    const int32 value = ReadArchiveInt(stored.value.View());
    for (const PlumeEnumValue& declared : PlumeTypeRegistry::EnumValues(type)) {
        if (declared.value == value) {
            return Result<void>::Success();
        }
    }

    Log::Error(LogPlume,
               "Stored parameter {Name} has value {Value} that enum {Type} does not declare", name,
               value, PlumeTypeRegistry::Name(type));
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 매개변수 하나의 타입을 찾고 저장 형식과 값을 검사한다.
Result<PlumeTypeId> CheckArchiveParameter(const PlumeStoredParameter& stored,
                                          NamePool& names) noexcept {
    auto texts = AcquireArchiveTexts(stored, names);
    if (!texts) {
        return Result<PlumeTypeId>::Failure(texts.Error());
    }

    const StringView name = texts.Value().name.View();
    const StringView typeName = texts.Value().type.View();
    auto type = PlumeTypeRegistry::Find(typeName);
    if (!type) {
        Log::Error(LogPlume, "Stored parameter {Name} has unknown type {Type}", name, typeName);
        return Result<PlumeTypeId>::Failure(ErrorCode::NotFound);
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type.Value());
    if (!layout->IsStoreType()) {
        Log::Error(LogPlume, "Stored parameter {Name} has type {Type} that a store cannot hold",
                   name, typeName);
        return Result<PlumeTypeId>::Failure(ErrorCode::InvalidArgument);
    }

    const usize expected = ArchiveValueBytes(type.Value(), *layout);
    if (stored.value.Size() != expected) {
        Log::Error(LogPlume,
                   "Stored parameter {Name} has {Actual} value bytes, type {Type} needs {Expected}",
                   name, stored.value.Size(), typeName, expected);
        return Result<PlumeTypeId>::Failure(ErrorCode::CorruptData);
    }

    if (auto valid = CheckArchiveValue(stored, name, type.Value(), *layout); !valid) {
        return Result<PlumeTypeId>::Failure(valid.Error());
    }

    return type;
}

Result<void> WriteArchiveValue(const PlumeStoredParameter& stored, StringView name,
                               PlumeTypeId type, int32 index, Span<const ObjectHandle> objects,
                               usize& nextObject, PlumeParameterStore& store) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout->typeClass == PlumeTypeClass::Object) {
        return store.SetObject(name, objects[nextObject++]);
    }

    if (layout->typeClass == PlumeTypeClass::DataPort) {
        return store.SetPort(name, objects[nextObject++]);
    }

    if (type == PlumeTypes::Position) {
        return store.SetPosition(name, ReadArchivePosition(stored.value.View()));
    }

    return store.SetValueAt(index, stored.value.View());
}

// 먼저 더한 count개를 지운다. 이름 원문은 검사 단계에서 이미 읽혔으므로 lease·제거 실패는 계약
// 밖이다 — 그 매개변수는 남기고 원인을 Error 로그로 남긴다.
void RemoveArchiveAdded(Span<const PlumeStoredParameter> parameters, usize count, NamePool& names,
                        PlumeParameterStore& store) noexcept {
    for (usize index = 0; index < count; ++index) {
        auto name = names.Acquire(parameters[index].name);
        if (!name) {
            Log::Error(LogPlume,
                       "Added stored parameter {Index} could not be removed: name lookup failed "
                       "({Error})",
                       index, ErrorCodeName(name.Error()));
            continue;
        }

        if (auto removed = store.RemoveParameter(name.Value().View()); !removed) {
            Log::Error(LogPlume, "Added stored parameter {Name} could not be removed ({Error})",
                       name.Value().View(), ErrorCodeName(removed.Error()));
        }
    }
}

// 매개변수 하나를 store에 더하고 값을 쓴다. 더했으면 added가 true다.
Result<void> LoadArchiveParameter(const PlumeStoredParameter& stored,
                                  Span<const ObjectHandle> objects, usize& nextObject,
                                  NamePool& names, PlumeParameterStore& store,
                                  bool& added) noexcept {
    added = false;
    auto texts = AcquireArchiveTexts(stored, names);
    if (!texts) {
        return Result<void>::Failure(texts.Error());
    }

    const StringView name = texts.Value().name.View();
    const PlumeTypeId type = PlumeTypeRegistry::Find(texts.Value().type.View()).Value();
    // 결합 없는 저장소라 AddParameter는 실패하면 아무것도 더하지 않는다(5.8절 결합 재구성 없음).
    auto index = store.AddParameter(name, type);
    if (!index) {
        Log::Error(LogPlume, "Stored parameter {Name} could not be added ({Error})", name,
                   ErrorCodeName(index.Error()));
        return Result<void>::Failure(index.Error());
    }

    added = true;
    if (auto written =
            WriteArchiveValue(stored, name, type, index.Value(), objects, nextObject, store);
        !written) {
        Log::Error(LogPlume, "Stored parameter {Name} value could not be written ({Error})", name,
                   ErrorCodeName(written.Error()));
        return written;
    }

    return Result<void>::Success();
}

} // namespace

Result<PlumeTypeId> PlumeCheckStoredParameter(const PlumeStoredParameter& stored,
                                              NamePool& names) noexcept {
    return CheckArchiveParameter(stored, names);
}

usize PlumeStoredValueBytes(PlumeTypeId type) noexcept {
    return ArchiveValueBytes(type, *PlumeTypeRegistry::Layout(type));
}

bool PlumeStoredHoldsObject(PlumeTypeId type) noexcept {
    return IsArchiveObjectClass(PlumeTypeRegistry::Layout(type)->typeClass);
}

Result<void> SavePlumeParameters(const PlumeParameterStore& store, NamePool& names,
                                 Array<PlumeStoredParameter>& parameters,
                                 Array<ObjectHandle>& objects) noexcept {
    parameters.Clear();
    objects.Clear();
    for (int32 index = 0; index < store.Count(); ++index) {
        if (auto saved = SaveArchiveParameter(store, index, names, parameters, objects); !saved) {
            parameters.Clear();
            objects.Clear();
            return saved;
        }
    }

    return Result<void>::Success();
}

Result<void> LoadPlumeParameters(Span<const PlumeStoredParameter> parameters,
                                 Span<const ObjectHandle> objects, NamePool& names,
                                 PlumeParameterStore& store) noexcept {
    if (store.BindingCount() != 0 || store.SourceCount() != 0) {
        Log::Error(LogPlume,
                   "Stored parameters can only be loaded into an unbound store ({Bindings} "
                   "bindings, {Sources} sources)",
                   store.BindingCount(), store.SourceCount());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize objectCount = 0;
    for (const PlumeStoredParameter& stored : parameters) {
        auto type = CheckArchiveParameter(stored, names);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        const PlumeTypeClass typeClass = PlumeTypeRegistry::Layout(type.Value())->typeClass;
        objectCount += IsArchiveObjectClass(typeClass) ? 1 : 0;
    }

    if (objectCount != objects.Size()) {
        Log::Error(LogPlume,
                   "Stored parameters need {Expected} objects but the object table has {Actual}",
                   objectCount, objects.Size());
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    usize nextObject = 0;
    for (usize index = 0; index < parameters.Size(); ++index) {
        bool added = false;
        if (auto loaded =
                LoadArchiveParameter(parameters[index], objects, nextObject, names, store, added);
            !loaded) {
            RemoveArchiveAdded(parameters, added ? index + 1 : index, names, store);
            return loaded;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
