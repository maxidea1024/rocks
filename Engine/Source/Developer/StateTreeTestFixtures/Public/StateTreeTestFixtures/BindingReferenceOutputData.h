#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <StateTreeTestFixtures/TestContextObject.h>

namespace rocks::state_tree_fixture {

// 참조를 내보내는 instance data다(Docs/Design/StateTree 12.10절 — 강한 참조 자리에는 쓰지 못한다).
ROCKS_STRUCT()
struct BindingReferenceOutputData {
    ROCKS_GENERATED_BODY()

    explicit BindingReferenceOutputData(Allocator& allocator) noexcept : soft(allocator) {
    }

    ROCKS_PROPERTY(BindOutput) WeakObjectRef<TestContextObject> weak;
    ROCKS_PROPERTY(BindOutput) SoftObjectRef<TestContextObject> soft;
};

} // namespace rocks::state_tree_fixture
