#pragma once

#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 고를 수 있는 클래스 하나다(Docs/Design/RocksStrata 56.3절 — CollectClassChoices).
struct ClassChoice {
    TypeId type{};
    // 표시 이름이다.
    Text name{};
    // 도움말이다. 없으면 빈 글이다.
    Text help{};
    ui::VectorImageKey icon{};
};

} // namespace rocks::editor
