#pragma once

#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 설정 화면 절 하나의 덮어쓰기다(Docs/Design/RocksStrata 31장 STD128 — UE
// ISettingsModule::RegisterSettings의 범주·표시 이름 자리). 편집기 모듈이 SettingsSections에
// 등록한다. 비운 칸은 기본 규칙을 따른다: 범주는 branch 규칙(Editor → General, Game → Game, 기본
// branch → Engine, 플러그인 branch → branch 이름), 표시 이름은 타입 DisplayName(없으면 섹션 이름을
// 낱말로 나눈다), 설명은 타입 Help다. 글자는 영어 원문이다(편집 메타데이터 표시 문자열과 같다 —
// 현지화 LZ5가 함께 바꾼다). view는 등록 호출 동안만 빌린다(등록부가 복사한다).
//
// 사용 예(편집기 모듈 Startup):
//   (void)sections.Register({.type = GeneratedType<PhysicsSettings>::Id(), .category = "Engine",
//                            .displayName = "Physics"},
//                           "PhysicsEditor");
struct SettingsSectionDesc {
    // 덮어쓸 설정 struct 타입이다(ConfigContext에 등록된 것).
    TypeId type{};
    StringView category{};
    StringView displayName{};
    StringView description{};
};

} // namespace rocks::editor
