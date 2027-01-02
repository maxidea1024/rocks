#include "ChildActorTemplateApply.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <ObjectSerialization/PartialRecord.h>
#include <ObjectSerialization/StructRecord.h>
#include <Serialization/Record.h>
#include <World/World.h>
#include <World/WorldLog.h>

#include "ChildActorTemplateFields.h"

namespace rocks {

namespace child_actor_template_apply_cpp {
namespace {

// Build가 쓰지 못해 뺀 값이다.
struct DroppedValues {
    explicit DroppedValues(Allocator& allocator) noexcept : first(allocator) {
    }

    Result<void> Add(StringView name) noexcept {
        return count++ == 0 ? first.TryAssign(name) : Result<void>::Success();
    }

    uint32 count = 0;
    String first;
};

// bag의 값 하나를 builder에 옮긴다. 대상 클래스가 받지 않는 값이면 dropped에 적는다.
Result<void> AddValue(Allocator& allocator, World& world, const TypeLease& type,
                      const PropertyBag& bag, RecordBuilder& builder, DroppedValues& dropped,
                      bool& setsTick) noexcept {
    using namespace child_actor_template;
    for (const PropertyBagPropertyDesc& desc : bag.Descs()) {
        const usize index = type.FieldIndex(desc.id);
        bool fits = index != TypeLease::NoField && IsTemplateField(type, index);
        if (fits) {
            auto matches = MatchesField(allocator, type.Schema().fields[index], desc);
            if (!matches) {
                return Result<void>::Failure(matches.Error());
            }

            fits = matches.Value();
        }

        if (!fits) {
            if (auto noted = dropped.Add(desc.name.View()); !noted) {
                return noted;
            }

            continue;
        }

        auto record = SaveStructRecord(allocator, world.Objects(), world.Access(), bag.StructType(),
                                       bag.Data());
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        RecordUnit unit;
        bool found = false;
        if (auto read = FindRecordUnit(allocator, record.Value().View(),
                                       Span<const Guid>(&desc.id, 1), unit, found);
            !read) {
            return read;
        }

        if (!found) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        // 같은 필드가 두 번 있는 손상된 템플릿은 AlreadyExists다.
        if (auto added = builder.AddField(desc.id, unit.wireType, unit.payload); !added) {
            return added;
        }

        setsTick = setsTick || FieldName(type.Schema().fields[index]) == TickField;
    }

    return Result<void>::Success();
}

} // namespace
} // namespace child_actor_template_apply_cpp

Result<void> ChildActorTemplateApply::Build(World& world, const TypeLease& type,
                                            Span<const ChildActorTemplatePart> parts) noexcept {
    using namespace child_actor_template_apply_cpp;
    records_.Clear();
    tickObjects_.Clear();
    DroppedValues dropped(allocator_);
    for (const ChildActorTemplatePart& part : parts) {
        usize subobject = IndexNone;
        TypeLease owned;
        if (part.subobject != Guid{}) {
            const Span<const SubobjectSchema> table = type.Schema().subobjects;
            for (usize index = 0; index < table.Size(); ++index) {
                if (table[index].id == part.subobject) {
                    subobject = index;
                }
            }

            if (subobject == IndexNone) {
                for (const Array<PropertyBag>* list : {&part.values, &part.lazyValues}) {
                    for (const PropertyBag& bag : *list) {
                        for (const PropertyBagPropertyDesc& desc : bag.Descs()) {
                            if (auto noted = dropped.Add(desc.name.View()); !noted) {
                                return noted;
                            }
                        }
                    }
                }

                continue;
            }

            auto lease = world.Objects().Types().Acquire(table[subobject].type);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            owned = Move(lease.Value());
        }

        const TypeLease& target = subobject == IndexNone ? type : owned;
        RecordBuilder builder(allocator_, target.Schema().id, target.Schema().version,
                              child_actor_template::TemplateRecordLimits());
        bool setsTick = false;
        for (const Array<PropertyBag>* list : {&part.values, &part.lazyValues}) {
            for (const PropertyBag& bag : *list) {
                if (auto added =
                        AddValue(allocator_, world, target, bag, builder, dropped, setsTick);
                    !added) {
                    return added;
                }
            }
        }

        if (builder.FieldCount() == 0) {
            continue;
        }

        auto bytes = builder.Build();
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        auto slot = records_.TryEmplaceBack(allocator_);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        slot.Value()->subobject = subobject;
        slot.Value()->setsTick = setsTick;
        slot.Value()->bytes = Move(bytes.Value());
    }

    if (dropped.count != 0) {
        LogContextScope context("World", world.Name());
        Log::Warning(LogWorld,
                     "Child actor template has {Count} values that class {Class} no longer "
                     "accepts, starting with {Field}; the class defaults are used instead",
                     dropped.count,
                     StringView(type.Schema().toolName.Data(), type.Schema().toolName.Size()),
                     dropped.first.View());
    }

    return tickObjects_.TryReserve(records_.Size());
}

void ChildActorTemplateApply::AddTo(SpawnParams& params) noexcept {
    if (records_.IsEmpty()) {
        return;
    }

    params.prepare = &ChildActorTemplateApply::Prepare;
    params.setsTickSettings = &ChildActorTemplateApply::SetsTickSettings;
    params.user = this;
}

Result<void> ChildActorTemplateApply::Prepare(ConstructionContext& transaction, ObjectHandle actor,
                                              Span<const ObjectHandle> subobjects,
                                              void* user) noexcept {
    ChildActorTemplateApply& self = *static_cast<ChildActorTemplateApply*>(user);
    self.tickObjects_.Clear();
    // 템플릿은 객체 참조를 담지 않는다.
    PartialRecordReferences references;
    references.resolve = [](uint32, bool, void*) noexcept -> Result<ObjectHandle> {
        return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
    };
    PartialRecordOptions options;
#if !ROCKS_WITH_EDITOR_DATA
    options.policy.skippedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
#endif
    for (const ObjectRecord& record : self.records_) {
        if (record.subobject != IndexNone && record.subobject >= subobjects.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const ObjectHandle object =
            record.subobject == IndexNone ? actor : subobjects[record.subobject];
        if (auto applied = ApplyPartialRecord(self.allocator_, transaction, object,
                                              record.bytes.View(), references, options);
            !applied) {
            return applied;
        }

        if (record.setsTick) {
            if (auto noted = self.tickObjects_.TryPushBack(object); !noted) {
                return noted;
            }
        }
    }

    return Result<void>::Success();
}

bool ChildActorTemplateApply::SetsTickSettings(ObjectHandle object, void* user) noexcept {
    for (const ObjectHandle given : static_cast<ChildActorTemplateApply*>(user)->tickObjects_) {
        if (given == object) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
