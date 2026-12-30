#pragma once

#include <Core/Result.h>
#include <Object/PropertyPath.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;
class PathTarget;
struct EntityRef;

} // namespace rocks

namespace rocks::editor {

// SoftEntityId 값 자리 하나의 두 멤버 경로다. 값을 멤버로 나눠 읽고 쓴다(struct는 통째로 읽고 쓰지
// 못한다). 받은 경로의 키를 빌리므로 그 경로보다 오래 쓰지 않는다.
class EntityMemberPaths {
public:
    // path는 SoftEntityId 값까지의 경로다. 비었으면 InvalidArgument, 멤버를 더해 단계 상한을 넘으면
    // CapacityExceeded다.
    static Result<EntityMemberPaths> Of(PropertyPath path) noexcept;

    // target(객체나 분리한 상자)의 값을 out에 읽는다. 오류는 PathRead의 것이다.
    Result<void> Read(ObjectRegistry& registry, const ObjectAccessContext& access,
                      const PathTarget& target, EntityRef& out) const noexcept;

    // target의 값을 value로 바꾼다. 오류는 PathWrite의 것이고, 두 번째 멤버에서 실패하면 첫 멤버는
    // 바뀐 채다(isPartial 참).
    Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const PathTarget& target, const EntityRef& value,
                       bool& isPartial) const noexcept;

    // 값이 든 최상위 필드다.
    const Guid& TopField() const noexcept {
        return steps_[0].fieldId;
    }

private:
    PropertyPath Member(PathStep (&steps)[MaxPropertyPathSteps], const Guid& field) const noexcept;

    PathStep steps_[MaxPropertyPathSteps]{};
    usize count_ = 0;
    Span<const PathKey> keys_{};
};

} // namespace rocks::editor
