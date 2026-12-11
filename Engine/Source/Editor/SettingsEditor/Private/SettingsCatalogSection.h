#pragma once

#include "SettingsContainer.h"

#include <Core/Text/String.h>
#include <Meta/SettingsSchema.h>

namespace rocks::editor {

// 설정 화면 절 하나다(Docs/Design/RocksStrata 31장 31.4 세부 1 — 카탈로그 한 줄). branch·section·
// schema는 config 문맥의 등록을 빌린다(문맥 수명). 글자는 영어 원문이다(EditorDisplayText와 같다).
struct SettingsCatalogSection {
    TypeId type{};
    StringView branch{};
    StringView section{};
    const SettingsSchema* schema = nullptr;
    SettingsContainer container = SettingsContainer::ProjectSettings;
    String category;
    String displayName;
    String description;
    // 카탈로그 형식 등록부에 이 struct가 있다(없으면 절은 읽기 전용 — STD138).
    bool available = false;
};

} // namespace rocks::editor
