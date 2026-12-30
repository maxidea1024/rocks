#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// 강한 참조를 정적 배열로 쥔 component다. undo가 기록할 수 없는 모양이라 참조를 끊는 편집이
// 거부하는지 본다(Docs/Design/RocksStrata/59-ActorDuplicate.ko.md 59.9절).
ROCKS_CLASS()
class FixedReferenceComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    ROCKS_PROPERTY() ObjectRef<Object> pair[2];
};

} // namespace rocks::world_fixture
