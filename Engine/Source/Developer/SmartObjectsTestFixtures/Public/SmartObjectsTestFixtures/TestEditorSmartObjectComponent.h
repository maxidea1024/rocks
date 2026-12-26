#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectComponent.h>

namespace rocks::smart_object_fixture {

// 쿠킹이 빼는 Smart Object 컴포넌트다. 모음에 들지 않아야 한다(Docs/Design/SmartObject 7.4절).
ROCKS_CLASS(EditorOnly)
class TestEditorSmartObjectComponent final : public SmartObjectComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit TestEditorSmartObjectComponent(Allocator& allocator) noexcept
        : SmartObjectComponent(allocator) {
    }
};

} // namespace rocks::smart_object_fixture
