#pragma once

#include "SettingsContainer.h"

#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/SettingsSchema.h>

namespace rocks::editor {

// 설정 화면 절 하나다(Docs/Design/RocksStrata 31장 31.4 세부 1 — 카탈로그 한 줄). branch·section·
// schema는 config 문맥의 등록을 빌린다(문맥 수명). 범주는 묶음 열쇠 글자이고 이름·설명은 메타데이터
// Text다(Docs/Design/Localization 6.2절 LZ5a3c — 그리는 창의 언어로 풀린다). 이동만 된다(Text).
struct SettingsCatalogSection {
    TypeId type{};
    StringView branch{};
    StringView section{};
    const SettingsSchema* schema = nullptr;
    SettingsContainer container = SettingsContainer::ProjectSettings;
    // 범주 열쇠다(기본 범주 셋이면 화면이 Loc 글로 보인다).
    String category;
    // 절 이름이다(덮어쓰기, 없으면 TypeDisplayName — 형식 등록부에 없는 절은 섹션 이름 낱말 나눔
    // 값). 정렬은 원문(SourcePattern) byte 순이다.
    Text displayName{};
    // 절 설명이다(덮어쓰기, 없으면 TypeHelp — 없으면 빈 Text).
    Text description{};
    // 카탈로그 형식 등록부에 이 struct가 있다(없으면 절은 읽기 전용 — STD138).
    bool available = false;
};

} // namespace rocks::editor
