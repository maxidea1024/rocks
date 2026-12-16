#pragma once

#include <Config/ConfigContext.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Platform/File.h>
#include <SettingsEditor/ProjectSettingWrite.h>

// 설정 화면 밖 프로젝트 설정 쓰기다(Docs/Design/RocksStrata 31장 세부 16 — UE
// UGameMapsSettings::SetGlobalDefaultGameMode + ISettingsSection::Save). 모듈 공개 이음
// (SettingsEditorModuleApi)이 부르고 시험이 직접 부른다. 소유 스레드 전용이다.
namespace rocks::editor {

// config에 프로젝트 층이 있는지다(SettingsTarget::CanWrite(ProjectSettings)와 같은 판정 — 프로젝트
// 폴더가 있다).
bool CanWriteProjectSettingsLayer(const config::ConfigContext& config) noexcept;

// 설정 struct type의 필드 field에 jsonValue(compact JSON 값 글자)를 프로젝트 층 파일에 쓰고
// Sync한다. 오류: 빈 field·jsonValue InvalidArgument, 미등록 type NotFound, Editor branch(사용자
// 층) InvalidArgument, 층 없음 PermissionDenied, 층 입력 거부 InvalidArgument, 파일 읽기·쓰기
// 오류. 실패면 config 값은 그대로다.
//
// 사용 예:
//   auto written = WriteProjectSettingField(allocator, config, files,
//                                           GeneratedType<MapsSettings>::Id(),
//                                           "globalDefaultDirector", "\"ArenaDirector\"");
Result<ProjectSettingWrite> WriteProjectSettingField(Allocator& allocator,
                                                     config::ConfigContext& config,
                                                     platform::FileSystem& files, TypeId type,
                                                     StringView field,
                                                     StringView jsonValue) noexcept;

} // namespace rocks::editor
