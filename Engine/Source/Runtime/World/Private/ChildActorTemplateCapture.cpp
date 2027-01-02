#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/ChildActorTemplatePart.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

#if ROCKS_WITH_EDITOR_DATA
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <ObjectSerialization/StructRecord.h>
#include <Serialization/Record.h>

#include "ChildActorTemplateApply.h"
#include "ChildActorTemplateFields.h"

// 살아 있는 Actor에서 자식 Actor 템플릿을 만든다(World::CaptureChildActorTemplate — Docs/Design/
// EngineRuntime 47.12절).
namespace rocks {

namespace child_actor_template_capture_cpp {
namespace {

// 부착을 풀며 다시 계산한 scale의 오차다.
constexpr double ScaleTolerance = 1.0e-6;

// 객체 하나의 수집이다.
struct ObjectCapture {
    ObjectRegistry& registry;
    ObjectAccessContext access;
    Allocator& allocator;
    ObjectHandle object;
    bool isRoot = false;
    // 클래스의 @tick이 정하는 비트와, 지금 값이 @tick 값과 같은지다.
    uint8 tickSet = 0;
    bool matchesClassTick = true;
};

// 경로의 첫 단계가 field인지다.
bool IsUnder(const PropertyPathBuffer& path, Guid field) noexcept {
    return path.count != 0 && path.steps[0].fieldId == field;
}

// tickSettings의 바뀐 멤버가 @tick이 정하는 것뿐인지다.
bool IsClassTickMember(const TypeLease& tick, const PropertyPathBuffer& path,
                       uint8 tickSet) noexcept {
    if (path.count < 2) {
        return false;
    }

    for (const FieldSchema& member : tick.Struct().Schema().fields) {
        if (member.id != path.steps[1].fieldId) {
            continue;
        }

        const StringView name = child_actor_template::FieldName(member);
        return (name == "phase" && (tickSet & ExternalTickPhaseSet) != 0) ||
               (name == "intervalSeconds" && (tickSet & ExternalTickIntervalSet) != 0) ||
               (name == "priority" && (tickSet & ExternalTickPrioritySet) != 0);
    }

    return false;
}

Result<bool> IsChanged(const ObjectCapture& capture, const FieldSchema& field,
                       Span<const PropertyPathBuffer> changed) noexcept {
    const bool tick = capture.tickSet != 0 &&
                      child_actor_template::FieldName(field) == child_actor_template::TickField;
    if (tick && !capture.matchesClassTick) {
        return Result<bool>::Success(true);
    }

    TypeLease tickType;
    if (tick) {
        auto lease = capture.registry.Types().AcquireValueType(field.value.type, TypeKind::Struct);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        tickType = Move(lease.Value());
    }

    for (const PropertyPathBuffer& path : changed) {
        if (IsUnder(path, field.id) &&
            (!tick || !IsClassTickMember(tickType, path, capture.tickSet))) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

// field의 wire 값 하나를 담은 묶음을 만든다. 묶음이 담지 못하면 Unsupported,
// 너무 크면 CapacityExceeded다.
Result<PropertyBag> MakeBag(const ObjectCapture& capture, const FieldSchema& field,
                            const RecordUnit& unit) noexcept {
    const auto fail = [](ErrorCode error) noexcept {
        return Result<PropertyBag>::Failure(error == ErrorCode::OutOfMemory ||
                                                    error == ErrorCode::CapacityExceeded
                                                ? error
                                                : ErrorCode::Unsupported);
    };
    PropertyBagPropertyDesc desc(capture.allocator);
    auto described = child_actor_template::DescribeField(field, desc);
    if (!described) {
        return fail(described.Error());
    }

    if (!described.Value()) {
        return fail(ErrorCode::Unsupported);
    }

    auto layout = capture.registry.Types().PropertyBags().Acquire(
        Span<const PropertyBagPropertyDesc>(&desc, 1));
    if (!layout) {
        return fail(layout.Error());
    }

    PropertyBag bag;
    if (auto made = bag.EmplaceLayout(Move(layout.Value()), capture.registry.ObjectAllocator());
        !made) {
        return fail(made.Error());
    }

    const TypeSchema& shape = bag.StructType().Struct().Schema();
    RecordBuilder builder(capture.allocator, shape.id, shape.version,
                          child_actor_template::TemplateRecordLimits());
    if (auto added = builder.AddField(desc.id, unit.wireType, unit.payload); !added) {
        return fail(added.Error());
    }

    auto record = builder.Build();
    if (!record) {
        return fail(record.Error());
    }

    // struct 안의 null 아닌 객체 참조는 여기서 거부된다.
    if (auto loaded = LoadStructRecord(capture.allocator, capture.registry, capture.access,
                                       record.Value().View(), bag.StructType(), bag.Data());
        !loaded) {
        return fail(loaded.Error());
    }

    return Result<PropertyBag>::Success(Move(bag));
}

// 루트의 상대 Transform에서 위치와 회전을 기본값의 것으로 바꾼다. 남은 차이가 없으면 거짓이다.
Result<bool> KeepScaleOnly(const ObjectCapture& capture, const FieldSchema& field,
                           const NodeBaseline& baseline, PropertyBag& bag) noexcept {
    RecordUnit unit;
    bool found = false;
    if (auto read = FindRecordUnit(capture.allocator, baseline.record,
                                   Span<const Guid>(&field.id, 1), unit, found);
        !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (!found) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    auto base = MakeBag(capture, field, unit);
    if (!base) {
        return Result<bool>::Failure(base.Error());
    }

    const StringView name = child_actor_template::FieldName(field);
    auto original = base.Value().GetStruct(name, field.value.type);
    auto current = bag.GetStruct(name, field.value.type);
    if (!original || !current) {
        return Result<bool>::Failure(!original ? original.Error() : current.Error());
    }

    Transform kept = *static_cast<const Transform*>(original.Value());
    const Vec3d scale = static_cast<const Transform*>(current.Value())->scale;
    if (math::IsNearlyEqual(scale.x, kept.scale.x, ScaleTolerance) &&
        math::IsNearlyEqual(scale.y, kept.scale.y, ScaleTolerance) &&
        math::IsNearlyEqual(scale.z, kept.scale.z, ScaleTolerance)) {
        return Result<bool>::Success(false);
    }

    kept.scale = scale;
    if (auto set = bag.SetStruct(name, field.value.type, &kept); !set) {
        return Result<bool>::Failure(set.Error());
    }

    return Result<bool>::Success(true);
}

// 템플릿에 담을 필드인지다. 루트의 부착은 ChildActorComponent가 정한다.
bool IsCaptured(const ObjectCapture& capture, const TypeLease& lease, usize index) noexcept {
    const FieldSchema& field = lease.Schema().fields[index];
    return child_actor_template::IsTemplateField(lease, index) &&
           !(capture.isRoot &&
             child_actor_template::FieldName(field) == child_actor_template::RootSocketField);
}

void LogUnsupported(const ObjectCapture& capture, StringView field) noexcept {
    Log::Error(LogWorld,
               "Field {Field} of object #{Object} has a value that a child actor template cannot "
               "store, such as an object reference",
               field, capture.object.slot);
}

void LogTooLarge(ObjectHandle object, StringView field) noexcept {
    Log::Error(LogWorld,
               "Object #{Object} is too large to store as a child actor template (field {Field})",
               object.slot, field);
}

// 객체의 다른 값을 part에 담는다. 담을 수 없는 값이 있으면 모두 로그로 남기고 supported를 내린다.
Result<void> CaptureObject(const ObjectCapture& capture, ChildActorTemplatePart& part,
                           bool& supported) noexcept {
    auto lease = capture.registry.AcquireType(capture.access, capture.object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto baseline = AcquireObjectBaseline(capture.registry, capture.access, capture.object,
                                          ClassDefaultsConfiguration::Editor, capture.allocator);
    if (!baseline) {
        return Result<void>::Failure(baseline.Error());
    }

    const NodeBaseline& base = baseline.Value().baseline;
    Array<PropertyPathBuffer> changed(capture.allocator);
    if (auto found = FindChangedFields(capture.registry, capture.access, capture.object, base,
                                       capture.allocator, changed);
        !found) {
        return found;
    }

    // 살아 있는 객체 참조는 0이 아닌 번호로 적어 묶음이 거부하게 한다.
    ObjectRecordReferences references;
    references.number = [](ObjectHandle, bool, void*) noexcept -> Result<uint32> {
        return Result<uint32>::Success(1);
    };
    Array<uint8> record(capture.allocator);
    RecordUnitIndex units(capture.allocator);
    const TypeSchema& schema = lease.Value().Schema();
    for (usize index = 0; index < schema.fields.Size(); ++index) {
        const FieldSchema& field = schema.fields[index];
        if (!IsCaptured(capture, lease.Value(), index)) {
            continue;
        }

        auto differs = IsChanged(capture, field, changed.View());
        if (!differs) {
            return Result<void>::Failure(differs.Error());
        }

        if (!differs.Value()) {
            continue;
        }

        if (record.IsEmpty()) {
            auto encoded = EncodeObjectRecord(capture.allocator, capture.registry, capture.access,
                                              capture.object, references);
            if (!encoded) {
                return Result<void>::Failure(encoded.Error());
            }

            record = Move(encoded.Value());
            if (auto opened = units.Open(record.View()); !opened) {
                return opened;
            }
        }

        RecordUnit unit;
        bool found = false;
        if (auto read = units.Find(Span<const Guid>(&field.id, 1), unit, found); !read) {
            return read;
        }

        const StringView name = child_actor_template::FieldName(field);
        auto bag = found ? MakeBag(capture, field, unit)
                         : Result<PropertyBag>::Failure(ErrorCode::Unsupported);
        if (!bag) {
            if (bag.Error() == ErrorCode::CapacityExceeded) {
                LogTooLarge(capture.object, name);
            }

            if (bag.Error() != ErrorCode::Unsupported) {
                return Result<void>::Failure(bag.Error());
            }

            LogUnsupported(capture, name);
            supported = false;
            continue;
        }

        if (capture.isRoot && name == child_actor_template::RootTransformField) {
            auto kept = KeepScaleOnly(capture, field, base, bag.Value());
            if (!kept) {
                return Result<void>::Failure(kept.Error());
            }

            if (!kept.Value()) {
                continue;
            }
        }

        Array<PropertyBag>& list =
            HasFlag(field.flags, FieldFlags::LazyLoad) ? part.lazyValues : part.values;
        if (auto pushed = list.TryPushBack(Move(bag.Value())); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool SameTickSettings(const TickSettings& left, const TickSettings& right) noexcept {
    return left.phase == right.phase && left.intervalSeconds == right.intervalSeconds &&
           left.priority == right.priority;
}

} // namespace
} // namespace child_actor_template_capture_cpp

Result<void> World::CaptureChildActorTemplate(ObjectHandle source,
                                              Array<ChildActorTemplatePart>& out) noexcept {
    using namespace child_actor_template_capture_cpp;
    out.Clear();
    if (FindActorRecord(source) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Array<DeclaredSubobjectValue> objects(allocator_);
    if (auto sized = objects.TryResize(MaxClassSubobjects + 1); !sized) {
        return sized;
    }

    // 첫 칸은 Actor 자신이다.
    objects[0].object = source;
    auto read = objects_.ReadDeclaredSubobjects(
        Access(), source, Span<DeclaredSubobjectValue>(objects.Data() + 1, MaxClassSubobjects));
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    LogContextScope context("World", Name());
    Array<ChildActorTemplatePart> parts(out.GetAllocator());
    bool supported = true;
    for (usize index = 0; index <= read.Value(); ++index) {
        const ObjectHandle object = objects[index].object;
        if (object.IsNull()) {
            continue;
        }

        ObjectCapture capture{objects_, Access(), allocator_, object};
        capture.isRoot = object == RootOf(source);
        const auto readTick = [this, &capture, object](const Object& value,
                                                       TickSettings settings) noexcept {
            const TickSettings before = settings;
            const bool applied = ApplyExternalTickDefaults(value, object, settings);
            const TypeLease type = value.GetType();
            capture.tickSet = applied ? type.Ops().externalInstance.tickDefaults.set : uint8{0};
            capture.matchesClassTick = SameTickSettings(before, settings);
        };
        auto ticked =
            index == 0
                ? With<Actor>(object,
                              [&](Actor& actor) noexcept { readTick(actor, actor.tickSettings_); })
                : With<Component>(object, [&](Component& component) noexcept {
                      readTick(component, component.tickSettings_);
                  });
        if (!ticked) {
            return ticked;
        }

        ChildActorTemplatePart part(out.GetAllocator());
        part.subobject = objects[index].id;
        if (auto captured = CaptureObject(capture, part, supported); !captured) {
            return captured;
        }

        if (part.values.IsEmpty() && part.lazyValues.IsEmpty()) {
            continue;
        }

        if (auto pushed = parts.TryPushBack(Move(part)); !pushed) {
            return pushed;
        }
    }

    if (!supported) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 쓸 때는 배열을 원소마다 Record로 풀어 더 커진다. 담은 템플릿으로 자식을 만들지 못하는 일이
    // 없게 여기서 한 번 바꿔 본다.
    auto type = objects_.AcquireType(Access(), source);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    ChildActorTemplateApply check(allocator_);
    if (auto built = check.Build(*this, type.Value(), parts.View()); !built) {
        if (built.Error() == ErrorCode::CapacityExceeded) {
            LogTooLarge(source, "all values");
        }

        return built;
    }

    out = Move(parts);
    return Result<void>::Success();
}

} // namespace rocks
#endif
