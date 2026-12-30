#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과 채널 payload 변수 하나다(Docs/Design/Plume/12-GameplayIntegration.ko.md 12.4절). type은
// PlumeTypeRegistry 이름이다(게임 쪽은 position·double 허용).
ROCKS_STRUCT()
struct PlumeChannelVariable {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() Name type;
};

} // namespace rocks
