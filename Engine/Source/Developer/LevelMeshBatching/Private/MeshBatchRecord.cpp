#include <LevelMeshBatching/MeshBatchRecord.h>

#include "MeshBatchLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Base/NumericLimits.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::mesh_batch {

namespace {

constexpr StringView RecordSkippedNames[] = {
    "relativeTransform",   "attachParent",           "attachSocket",   "absoluteLocation",
    "absoluteRotation",    "absoluteScale",          "componentLabel", "perInstanceSmData",
    "numCustomDataFloats", "perInstanceSmCustomData"};

// 인스턴스 거리 필드는 정수 cm다. 올림해 작은 양수가 0(끄기)이 되지 않게 한다.
int32 WholeCentimeters(float distance) noexcept {
    if (!(distance > 0.0f)) {
        return 0;
    }

    const double whole = math::Ceil(double(distance));
    return whole >= double(NumericLimits<int32>::Max()) ? NumericLimits<int32>::Max()
                                                        : static_cast<int32>(whole);
}

Guid RecordFieldId(Span<const FieldSchema> fields, StringView name) noexcept {
    for (const FieldSchema& field : fields) {
        const Span<const char> shown = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(shown.Data(), shown.Size()) == name) {
            return field.id;
        }
    }

    return {};
}

// 값에 객체 참조가 있는지만 본다. 불리면 그 컴포넌트는 묶지 않는다.
Result<uint32> RejectRecordReference(ObjectHandle, bool, void* user) noexcept {
    *static_cast<bool*>(user) = true;
    return Result<uint32>::Failure(ErrorCode::Unsupported);
}

// 값에 있는 객체 참조를 비운다.
Result<uint32> DropRecordReference(ObjectHandle, bool, void*) noexcept {
    return Result<uint32>::Success(0);
}

bool ContainsField(Span<const Guid> fields, const Guid& id) noexcept {
    for (const Guid& field : fields) {
        if (field == id) {
            return true;
        }
    }

    return false;
}

} // namespace

// 결과 record에서 이름의 필드에 넣을 값이다(없으면 원본이나 기본값 그대로).
struct ComponentRecorder::Correction {
    enum class Kind : uint8 {
        Bool,
        Integer,
        Float
    };

    StringView name;
    Kind kind = Kind::Bool;
    double value = 0.0;
};

Span<const StringView> SkippedFieldNames() noexcept {
    return Span<const StringView>(RecordSkippedNames);
}

ComponentRecorder::ComponentRecorder(Allocator& allocator) noexcept
    : allocator_(allocator), skipFields_(allocator), resetFields_(allocator) {
}

Result<void> ComponentRecorder::Open(World& world, const ComponentRecordOptions& options) noexcept {
    world_ = &world;
    dropsReferences_ = options.dropsReferences;
    acceptsDerived_ = options.acceptsDerived;
    const TypeId target = options.target == TypeId{}
                              ? GeneratedType<InstancedStaticMeshComponent>::Id()
                              : options.target;
    auto lease = world.Objects().Types().Acquire(target);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    target_ = Move(lease.Value());
    if (!target_.IsNativeA(NativeTypeKey<StaticMeshComponent>())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    writesInstances_ = target_.IsNativeA(NativeTypeKey<InstancedStaticMeshComponent>());
    auto baseline = AcquireNodeBaseline(target_, nullptr, Guid{},
                                        ClassDefaultsConfiguration::Editor, allocator_);
    if (!baseline) {
        return Result<void>::Failure(baseline.Error());
    }

    if (!baseline.Value().present) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    defaults_ = baseline.Value().record;
    skipFields_.Clear();
    const auto& fields = target_.Schema().fields;
    for (const StringView name : RecordSkippedNames) {
        const Guid id = RecordFieldId(fields, name);
        if (id == Guid{}) {
            // 편집기 데이터가 없는 빌드에는 표시 이름 필드가 없다.
            continue;
        }

        if (!skipFields_.TryPushBack(id)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    resetFields_.Clear();
    for (const StringView name : options.resetFields) {
        const Guid id = RecordFieldId(fields, name);
        if (id == Guid{}) {
            Log::Error(LogMeshBatch, "Components of type {Type} have no field {Field} to reset",
                       target, name);
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto added = resetFields_.TryPushBack(id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool ComponentRecorder::Accepts(const TypeLease& source) const noexcept {
    if (!writesInstances_) {
        return acceptsDerived_ ? source.IsA(target_.Schema().id)
                               : source.Schema().id == target_.Schema().id;
    }

    if (acceptsDerived_) {
        return source.IsNativeA(NativeTypeKey<StaticMeshComponent>());
    }

    return source.Schema().id == target_.Schema().id ||
           source.Schema().id == GeneratedType<StaticMeshComponent>::Id();
}

Result<void> ComponentRecorder::Encode(ObjectHandle component, const OwnerValues& owner,
                                       ComponentRecord& out) noexcept {
    out.bytes.Clear();
    out.skipped = false;
    out.standsAlone = false;
    World& world = *world_;
    auto type = world.Objects().AcquireType(world.Access(), component);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const bool isInstanced = type.Value().IsNativeA(NativeTypeKey<InstancedStaticMeshComponent>());
    if (!Accepts(type.Value())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    float minDraw = 0.0f;
    float maxDraw = 0.0f;
    bool hidden = false;
    auto read = world.With<StaticMeshComponent>(component, [&](StaticMeshComponent& mesh) noexcept {
        minDraw = mesh.MinDrawDistance();
        maxDraw = mesh.EffectiveMaxDrawDistance();
        hidden = mesh.IsHiddenInGame();
    });
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    // 이벤트 바인딩까지 켜서 참조가 있는지 먼저 본다. 결과 record에는 이벤트를 담지 않는다.
    bool holdsReference = false;
    ObjectRecordReferences references;
    references.number = dropsReferences_ ? &DropRecordReference : &RejectRecordReference;
    references.user = &holdsReference;
    ObjectRecordOptions options;
    options.skipFields = skipFields_.View();
    options.events = !dropsReferences_;
    auto checked = EncodeObjectRecord(allocator_, world.Objects(), world.Access(), component,
                                      references, options);
    if (holdsReference) {
        out.skipped = true;
        out.reason = MeshBatchSkipReason::ObjectReference;
        return Result<void>::Success();
    }

    if (!checked) {
        return Result<void>::Failure(checked.Error());
    }

    options.events = false;
    auto encoded = EncodeObjectRecord(allocator_, world.Objects(), world.Access(), component,
                                      references, options);
    if (!encoded) {
        return Result<void>::Failure(encoded.Error());
    }

    const TypeSchema& schema = target_.Schema();
    const TypeSchema& sourceSchema = type.Value().Schema();
    auto source = RecordReader::Open(allocator_, encoded.Value().View(), sourceSchema.id,
                                     sourceSchema.version, sourceSchema.version);
    auto defaults =
        RecordReader::Open(allocator_, defaults_, schema.id, schema.version, schema.version);
    if (!source || !defaults) {
        return Result<void>::Failure(!source ? source.Error() : defaults.Error());
    }

    // 원본이 하나씩일 때와 묶음일 때 뜻이 달라지는 값이다(16.43.3절 3).
    constexpr usize MaxCorrections = 8;
    Correction corrections[MaxCorrections];
    usize count = 0;
    using Kind = Correction::Kind;
    if (hidden || owner.hidden) {
        corrections[count++] = {"hiddenInGame", Kind::Bool, 1.0};
    }

    if (owner.disablesCollision && writesInstances_) {
        corrections[count++] = {"disableCollision", Kind::Bool, 1.0};
    }

    if (isInstanced) {
        out.standsAlone = minDraw > 0.0f || maxDraw > 0.0f;
    } else if (writesInstances_) {
        corrections[count++] = {"multiBodyOverlap", Kind::Bool, 1.0};
        corrections[count++] = {"minDrawDistance", Kind::Float, 0.0};
        corrections[count++] = {"desiredMaxDrawDistance", Kind::Float, 0.0};
        corrections[count++] = {"instanceMinDrawDistance", Kind::Integer,
                                double(WholeCentimeters(minDraw))};
        corrections[count++] = {"instanceEndCullDistance", Kind::Integer,
                                double(WholeCentimeters(maxDraw))};
    }

    usize corrected = 0;
    RecordBuilder builder(allocator_, schema.id, schema.version);
    for (usize index = 0, fields = defaults.Value().FieldCount(); index < fields; ++index) {
        auto field = defaults.Value().Next();
        if (!field) {
            return Result<void>::Failure(field.Error());
        }

        const Guid id = field.Value().id;
        if (ContainsField(skipFields_.View(), id)) {
            continue;
        }

        const Correction* correction = nullptr;
        for (usize at = 0; at < count; ++at) {
            if (RecordFieldId(schema.fields, corrections[at].name) == id) {
                correction = &corrections[at];
                ++corrected;
            }
        }

        Result<void> added = Result<void>::Success();
        if (ContainsField(resetFields_.View(), id)) {
            added = builder.AddField(id, field.Value().wireType, field.Value().payload);
        } else if (correction != nullptr) {
            ArchiveWriter value(allocator_);
            WireType wire = WireType::Bool;
            switch (correction->kind) {
            case Kind::Bool:
                added = value.WriteBool(correction->value != 0.0);
                break;
            case Kind::Integer:
                wire = WireType::I64;
                added = value.WriteI64(static_cast<int64>(correction->value));
                break;
            case Kind::Float:
                wire = WireType::F32;
                added = value.WriteF32(static_cast<float>(correction->value));
                break;
            }

            // 필드의 형이 바뀌었는데 여기를 고치지 않은 것이다.
            if (added && static_cast<uint32>(wire) != field.Value().wireType) {
                added = Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            if (added) {
                added = builder.AddField(id, wire, value.View());
            }
        } else if (auto own = source.Value().Find(id); own) {
            added = builder.AddField(id, own.Value().wireType, own.Value().payload);
        } else if (own.Error() == ErrorCode::NotFound) {
            added = builder.AddField(id, field.Value().wireType, field.Value().payload);
        } else {
            added = Result<void>::Failure(own.Error());
        }

        if (!added) {
            return added;
        }
    }

    // 보정할 필드의 이름이 바뀌었는데 여기를 고치지 않은 것이다.
    if (corrected != count) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto built = builder.Build();
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    out.bytes = Move(built.Value());
    return Result<void>::Success();
}

} // namespace rocks::mesh_batch
