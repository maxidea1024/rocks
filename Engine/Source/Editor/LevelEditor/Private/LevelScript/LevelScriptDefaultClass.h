#pragma once

#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/ClassRef.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// 새 레벨 스크립트의 기반 클래스다(프로젝트 설정 GameplayClassesSettings::defaultLevelScriptClass —
// Docs/Design/LevelScript LD20, UE UEngine::LevelScriptActorClassName). 비었거나 none이면
// LevelScript다. 상속할 수 있는지는 보지 않는다(CheckLevelScriptBase의 몫). 오류: 설정이 settings에
// 등록되지 않음 NotFound(failure는 None), 그 밖은 ParseClassReferenceText 것(없는 이름 NotFound,
// LevelScript 파생 아님·이름 형식 아님 InvalidArgument)이고 failure(선택)에 그 종류를 싣는다.
//
// 사용 예:
//   ClassReferenceTextFailure why{};
//   auto base = ReadDefaultLevelScriptClass(*context.settings, *context.types, &why);
//   if (!base) { /* ClassReferenceTextFailureReason(why)를 알리고 멈춘다 */ }
Result<TypeId> ReadDefaultLevelScriptClass(const config::ConfigContext& settings,
                                           TypeRegistry& types,
                                           ClassReferenceTextFailure* failure = nullptr) noexcept;

} // namespace rocks::editor
