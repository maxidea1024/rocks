#include "EntityMemberPaths.h"

#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/PathTarget.h>
#include <Object/RuntimeTypeOps.h>
#include <World/EntityRef.h>
#include <World/SoftEntityId.generated.h>
#include <World/SoftEntityId.h>

// SoftEntityId 값 하나를 멤버 경로로 읽고 쓰기(Docs/Design/RocksStrata 18.6절 SetEntityReference,
// 29장 ST6d16).
namespace rocks::editor {

namespace {

// SoftEntityId 멤버의 FieldId다. 두 이름은 저장 형식이라 바뀌지 않는다.
Guid EntityMemberField(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<SoftEntityId>::Schema().fields) {
        const Span<const char> own = EffectiveToolName(field);
        if (StringView(own.Data(), own.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

const Guid& EntityField() noexcept {
    static const Guid Field = EntityMemberField("entity");
    return Field;
}

const Guid& SubPathField() noexcept {
    static const Guid Field = EntityMemberField("subPath");
    return Field;
}

} // namespace

Result<EntityMemberPaths> EntityMemberPaths::Of(PropertyPath path) noexcept {
    using Made = Result<EntityMemberPaths>;
    if (path.steps.IsEmpty()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (path.steps.Size() >= MaxPropertyPathSteps) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    EntityMemberPaths paths;
    for (const PathStep& step : path.steps) {
        paths.steps_[paths.count_++] = step;
    }

    paths.keys_ = path.keys;
    return Made::Success(paths);
}

PropertyPath EntityMemberPaths::Member(PathStep (&steps)[MaxPropertyPathSteps],
                                       const Guid& field) const noexcept {
    for (usize index = 0; index < count_; ++index) {
        steps[index] = steps_[index];
    }

    steps[count_] = PathStep{.fieldId = field};
    return PropertyPath{Span<const PathStep>(steps, count_ + 1), keys_};
}

Result<void> EntityMemberPaths::Read(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     const PathTarget& target, EntityRef& out) const noexcept {
    PathStep steps[MaxPropertyPathSteps]{};
    FieldValue value(out.subPath.GetAllocator());
    if (auto read = PathRead(registry, access, target, Member(steps, EntityField()), value);
        !read) {
        return read;
    }

    const Guid entity = value.guid;
    if (auto read = PathRead(registry, access, target, Member(steps, SubPathField()), value);
        !read) {
        return read;
    }

    if (auto copied = out.subPath.TryAssign(value.string.View()); !copied) {
        return copied;
    }

    out.entity = entity;
    return Result<void>::Success();
}

Result<void> EntityMemberPaths::Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      const PathTarget& target, const EntityRef& value,
                                      bool& isPartial) const noexcept {
    isPartial = false;
    PathStep steps[MaxPropertyPathSteps]{};
    FieldValue subPath(value.subPath.GetAllocator());
    subPath.kind = ValueKind::Utf8String;
    if (auto copied = subPath.string.TryAssign(value.subPath.View()); !copied) {
        return copied;
    }

    if (auto written = PathWrite(registry, access, target, Member(steps, SubPathField()), subPath);
        !written) {
        return written;
    }

    FieldValue entity(value.subPath.GetAllocator());
    entity.kind = ValueKind::Guid;
    entity.guid = value.entity;
    auto written = PathWrite(registry, access, target, Member(steps, EntityField()), entity);
    isPartial = !written;
    return written;
}

} // namespace rocks::editor
