#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleImplementation.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <SettingsEditor/ProjectSettingWrite.h>
#include <SettingsEditor/SettingsSectionEditing.h>
#include <SettingsEditor/SettingsSections.h>

namespace rocks {

class ModuleLoader;

} // namespace rocks

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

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

    // config에 프로젝트 층이 있어 WriteProjectSetting을 쓸 수 있는지다(31장 세부 16 — UE
    // CanSelectGameModeBlueprint 자리, 소스 관리 연동은 없다).
    virtual bool CanWriteProjectSettings(const config::ConfigContext& config) noexcept = 0;

    // 설정 화면 밖에서 프로젝트 설정 struct type의 필드 하나를 쓴다(31장 세부 16 — UE
    // UGameMapsSettings::SetGlobalDefaultGameMode + Maps 절 Save). jsonValue는 compact JSON 값
    // 글자다. 프로젝트 층 파일 `<Project>/Config/<Branch>.json5`에 쓰고 Sync한다(열린 설정 화면은
    // 바깥 변경으로 다시 읽는다). 기록부 밖이다. 오류: 빈 field·jsonValue InvalidArgument, 미등록
    // type NotFound, Editor branch InvalidArgument, 프로젝트 층 없음 PermissionDenied, 층 입력 거부
    // InvalidArgument, 파일 읽기·쓰기 오류(config 값은 그대로). 파일·층 오류와 가려진 멤버는 이
    // 모듈이 LogSettingsEditor로 남기고, 부르는 쪽은 자기 동작의 결과만 남긴다. shadowed는 이
    // 필드의 출처 맨 위가 프로젝트 층보다 강한지다(같은 값을 다시 써도 본다).
    //
    // 사용 예:
    //   auto written = settings->WriteProjectSetting(config, GeneratedType<MapsSettings>::Id(),
    //                                                "globalDefaultDirector", "\"ArenaDirector\"");
    //   if (written && written.Value().shadowed) { /* 더 강한 층이 가린다 — 알린다 */ }
    virtual Result<ProjectSettingWrite> WriteProjectSetting(config::ConfigContext& config,
                                                            TypeId type, StringView field,
                                                            StringView jsonValue) noexcept = 0;

    // 설정 struct type 하나를 자기 화면에서 고칠 창구를 연다(31장 세부 17 — UE
    // SAdvancedPreviewDetailsTab이 설정 객체를 직접 고치는 자리). 설정 화면과 같은 세션을 쥐고,
    // 창구를 부수면 놓는다. config·modules는 셸 재료다(PanelContext의 settings·modules). 오류:
    // 세션을 시작하지 못함(그 오류), 설정 목록에 없거나 노출 필드가 없는 type NotFound, 할당 실패.
    // 원인은 이 모듈이 LogSettingsEditor로 남긴다.
    //
    // 사용 예:
    //   auto editing =
    //       settings->EditSection(config, modules, GeneratedType<ProbeSettings>::Id());
    //   if (!editing) { /* 안내 글을 보인다 */ }
    virtual Result<UniquePtr<SettingsSectionEditing>>
    EditSection(config::ConfigContext& config, ModuleLoader& modules, TypeId type) noexcept = 0;

    // 설정 struct type의 절을 설정 화면에서 보인다(31장 세부 18 — UE ISettingsModule::ShowViewer).
    // branch가 `Editor`면 Editor Preferences, 아니면 Project Settings 패널을 앞에 세우고 그 절을
    // 고른다. config는 셸의 설정이다. 오류: 등록되지 않은 설정이나 화면에 서지 않는 절 NotFound,
    // 패널을 열지 못함(그 오류). 원인은 이 모듈이 LogSettingsEditor로 남긴다.
    //
    // 사용 예(편집기의 "Settings" 메뉴 항목):
    //   (void)settings->ShowSection(config, GeneratedType<ProbeSettings>::Id());
    virtual Result<void> ShowSection(config::ConfigContext& config, TypeId type) noexcept = 0;
};

} // namespace rocks::editor
