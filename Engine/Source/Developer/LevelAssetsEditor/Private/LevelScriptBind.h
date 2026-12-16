#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <LevelAssetsEditor/LevelScriptHooks.h>
#include <Object/AssetId.h>

// 임시 Registry에 Sparks runtime을 묶는 공용 단계다(Docs/Design/LevelPackage/03-SaveLoad.ko.md
// 3.7절 LP8a). 쓰는 곳은 임시 Registry를 만든 직후 BindLevelScriptRegistry를 부르고, Shutdown 뒤·
// 소멸 전에 ReleaseLevelScriptRegistry를 부른다(그 사이에 return이 없게).
namespace rocks::level_detail {

// binder가 있으면 registry를 묶고 bound를 참으로 한다(없으면 아무것도 하지 않고 성공 — bound 거짓).
// 오류: binder의 오류(Error 로그 — 레벨·용도·오류).
Result<void> BindLevelScriptRegistry(const LevelScriptRegistryBinder* binder,
                                     ObjectRegistry& registry, AssetId level, StringView use,
                                     bool& bound) noexcept;

// Shutdown 결과에 맞춰 묶음을 푼다: bound이고 Shutdown이 성공했으면 Release, Shutdown이 실패했으면
// (객체가 남음 — SR-D2 종료 순서를 지킬 수 없다) Release하지 않고 Error 로그를 남긴다(binder는 묶인
// 채 남아 다음 Bind가 거절된다).
void ReleaseLevelScriptRegistry(const LevelScriptRegistryBinder* binder, ObjectRegistry& registry,
                                bool bound, bool shutDown, AssetId level, StringView use) noexcept;

} // namespace rocks::level_detail
