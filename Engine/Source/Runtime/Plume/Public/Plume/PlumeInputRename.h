#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 버전 갱신 때 입력 이름 대응 하나다(Docs/Design/Plume/16-StackEditor.ko.md 16.9절 — 단순 이름
// 바꿈은 변환 hook 없이 이 표로 옮긴다. UE에 없는 개선).
ROCKS_STRUCT()
struct PlumeInputRename {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name from;
    ROCKS_PROPERTY() Name to;
};

} // namespace rocks
