#pragma once

#include <Core/Module/ModuleImplementation.h>
#include <SettingsEditor/SettingsSections.h>

namespace rocks::editor {

// SettingsEditor 모듈의 공개 이음이다(Docs/Design/RocksStrata 31장 — UE ISettingsModule). 다른
// Editor 모듈이 로더의 Find<SettingsEditorModuleApi>(ModuleName)로 절 덮어쓰기 등록부를 얻어 자기
// owner 이름으로 범주·표시 이름을 등록하고, 내릴 때 UnregisterOwner로 지운다. 소유 스레드(편집기
// UI 스레드) 전용이다.
//
// 사용 예(다른 Editor 모듈의 Startup):
//   auto* settings =
//       context.Loader().Find<SettingsEditorModuleApi>(SettingsEditorModuleApi::ModuleName);
//   if (settings != nullptr) {
//       (void)settings->Sections().Register(
//           {.type = id, .displayName = Loc("PhysicsEditor.Settings.Physics", "Physics")},
//           "Physics");
//   }
class SettingsEditorModuleApi : public ModuleImplementation {
public:
    static constexpr const char* ModuleName = "SettingsEditor";

    virtual SettingsSections& Sections() noexcept = 0;
};

} // namespace rocks::editor
