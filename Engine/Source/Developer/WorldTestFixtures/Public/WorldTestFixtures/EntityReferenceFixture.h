#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <World/Component.h>
#include <World/SoftEntityId.h>

namespace rocks::world_fixture {

// 저장되는 객체 참조(SoftEntityId) 편집 시험의 Component다(Docs/Design/RocksStrata 29장 ST6d16):
// 보통 필드, 이 Component만 고르는 필드(NoClear), 배열 원소, Map 값, setter가 있는
// 필드(anchorAssigned가 Apply가 불린 수), 고칠 수 없는 필드, 배치가 후보를 주는 Guid 필드.
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API EntityReferenceProbeComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit EntityReferenceProbeComponent(Allocator& allocator) noexcept
        : Component(allocator), target(allocator), part(allocator), others(allocator),
          keyed(allocator), shown(allocator), anchor_(allocator) {
    }

    const SoftEntityId& Anchor() const noexcept {
        return anchor_;
    }

    ROCKS_PROPERTY(Edit, Category = "Links") SoftEntityId target;
    ROCKS_PROPERTY(Edit, Category = "Links", NoClear,
                   AllowedTypes = "rocks::world_fixture::EntityReferenceProbeComponent")
    SoftEntityId part;
    ROCKS_PROPERTY(Edit, Category = "Links") Array<SoftEntityId> others;
    ROCKS_PROPERTY(Edit, Category = "Links") OrderedMap<int32, SoftEntityId> keyed;
    ROCKS_PROPERTY(DisplayOnly, Category = "Links") SoftEntityId shown;
    ROCKS_PROPERTY(Edit, Category = "Links") Guid choice {};
    ROCKS_NATIVE() uint32 anchorAssigned = 0;

private:
    void OnAnchorAssigned() noexcept {
        ++anchorAssigned;
    }

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnAnchorAssigned", Name = "anchor", Edit,
                   Category = "Links")
    SoftEntityId anchor_;
    ROCKS_SETTER(AssignAnchor, anchor_)
};

} // namespace rocks::world_fixture
