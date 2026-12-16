#pragma once

#include "../Outliner/OutlinerActions.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/ClassRef.h>

namespace rocks {

class TypeRegistry;
class World;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// World Override 메뉴의 Director 후보 하나다(Docs/Design/RocksStrata 41장 41.6절 1 — UE 클래스
// 선택기 한 줄).
struct DirectorClassChoice {
    TypeId type{};
    // 타입 표시 이름이다(TypeDisplayName — 정렬은 그 원문).
    Text displayName{};
};

// TypeId 텍스트 자리 크기다(Guid 36자 표기 + 여유 — 행 글·쓰기 글자).
inline constexpr usize DirectorIdTextBytes = 48;

// Transaction 제목이다(UE "Set Override Game Mode Class" — LevelEditorToolBar.cpp 966행).
inline constexpr StringView DirectorOverrideTitle = "Set Override Director Class";

// 등록된 클래스 중 GameDirector이거나 그 파생이고 Abstract·Deprecated·HiddenInPicker가 아닌 것을
// out에 채운다(41.6절 1 — UE bShowObjectRootClass라 GameDirector 자신도 든다). 순서는 원문 표시
// 이름 byte 순, 같으면 TypeId 순이다(Inspector 클래스 후보와 같다). out은 먼저 비운다. 오류는
// 등록부 것(목록 읽기·형 빌리기·표시 이름)이다.
//
// 사용 예:
//   Array<DirectorClassChoice> choices(allocator);
//   if (auto listed = CollectDirectorClasses(types, choices); !listed) { /* Warning */ }
Result<void> CollectDirectorClasses(TypeRegistry& types, Array<DirectorClassChoice>& out) noexcept;

// world의 유효 WorldSettings가 가진 directorOverride다(비면 빈 TypeId). 유효 WorldSettings가
// 없으면 NotFound, 읽기 오류는 World 것이다.
Result<TypeId> ReadDirectorOverride(World& world) noexcept;

// 프로젝트 기본 Director(MapsSettings::globalDefaultDirector — 타입 도구 이름 또는 TypeId 텍스트)를
// types로 푼다(41.6절 3 — UE GetGameModeClass(…, true)). 비었거나 none이면 빈 TypeId(실제로는 기본
// GameDirector)다. 오류: MapsSettings가 settings에 등록되지 않음 NotFound, 그 밖은
// ParseClassReferenceText 것(미등록 이름 NotFound, GameDirector 아님·이름 형식 아님
// InvalidArgument) — failure(선택)에 그 종류를 싣는다(설정 미등록이면 None).
//
// 사용 예:
//   ClassReferenceTextFailure why{};
//   auto project = ReadProjectDirector(*context.settings, *context.types, &why);
//   if (!project) { /* ClassReferenceTextFailureReason(why)로 Warning */ }
Result<TypeId> ReadProjectDirector(const config::ConfigContext& settings, TypeRegistry& types,
                                   ClassReferenceTextFailure* failure = nullptr) noexcept;

// type을 MapsSettings::globalDefaultDirector에 쓸 글자로 out에 둔다(41.6절 3): 타입 도구 이름,
// 없으면 TypeId 텍스트, 빈 TypeId는 빈 글자다. 오류: 형 빌리기(미등록 NotFound 등)·할당 실패.
Result<void> ProjectDirectorText(TypeRegistry& types, TypeId type, String& out) noexcept;

// ProjectDirectorText 글자를 JSON 문자열로 out에
// 둔다(SettingsEditorModuleApi::WriteProjectSetting의 jsonValue — 예: `"GameDirector"`, None은
// `""`). 오류는 ProjectDirectorText와 같다.
Result<void> ProjectDirectorValue(TypeRegistry& types, TypeId type, String& out) noexcept;

// target World의 유효 WorldSettings directorOverride를 type(빈 TypeId면 비움)으로 쓴다(Transaction
// DirectorOverrideTitle 하나 — undo 하나, UE OnSelectGameModeClassPicked World 쪽). 지금 값과
// 같으면 아무것도 하지 않고 성공이다(기록 없음). 대상이 유효하지 않으면 Rejected·UnknownDocument,
// 유효 WorldSettings가 없거나 읽을 수 없으면 Rejected·InvalidTarget, 필드가 없으면 Rejected·
// UnknownField다. 그 밖은 명령 결과 그대로다(형 검사는 SetProperty — ClassRef<Actor>).
CommandResult SetDirectorOverride(const OutlinerEditTarget& target, TypeId type) noexcept;

} // namespace rocks::editor
