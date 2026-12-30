#pragma once

#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 설정 화면 절 하나의 덮어쓰기다(Docs/Design/RocksStrata 31장 STD128 — UE
// ISettingsModule::RegisterSettings의 범주·표시 이름 자리). 편집기 모듈이 SettingsSections에
// 등록한다. 비운 칸은 기본 규칙을 따른다: 범주는 branch 규칙(Editor → General, Game → Game, 기본
// branch → Engine, 플러그인 branch → branch 이름), 표시 이름은 타입 표시 이름 Text
// (TypeDisplayName — UE GetSectionText), 설명은 타입 도움말 Text(TypeHelp)다. 범주는 묶음 열쇠
// 글자이고(UE FName CategoryName — 기본 범주 셋 밖의 열쇠는 값 글자로 보인다), 표시 이름·설명은
// 보이는 문구라 Text다(UE RegisterSettings의 FText — 등록하는 모듈이 Loc으로 준다, Docs/Design/
// Localization 6.2절 LZ5a3c). category view는 등록 호출 동안만 빌리고 Text는 등록부가 Clone한다.
// 이동만 된다(Text).
//
// 사용 예(편집기 모듈 Startup):
//   (void)sections.Register({.type = GeneratedType<PhysicsSettings>::Id(), .category = "Engine",
//                            .displayName = Loc("PhysicsEditor.Settings.Physics", "Physics")},
//                           "PhysicsEditor");
struct SettingsSectionDesc {
    // 덮어쓸 설정 struct 타입이다(ConfigContext에 등록된 것).
    TypeId type{};
    // 범주 열쇠다(비우면 branch 규칙).
    StringView category{};
    // 절 이름이다(빈 Text — 기본값 — 이면 타입 표시 이름).
    Text displayName{};
    // 절 설명이다(빈 Text면 타입 도움말).
    Text description{};
};

} // namespace rocks::editor
