#pragma once

#include "MakePrefabOptions.h"

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// settings의 MakePrefabUserSettings로 창의 처음 값을 만든다. 문맥이 없거나 설정이 등록되지 않았으면
// 기본값이다. pivotActor는 비운다.
MakePrefabOptions ReadMakePrefabOptions(const config::ConfigContext* settings) noexcept;

// 창에서 고른 값을 사용자 층에 쓰고 저장한다(UE FNewLevelInstanceParams를 설정에 UpdateFrom하는
// 것과 같다). 바뀐 것이 없거나 문맥이 없으면 아무것도 하지 않는다. 실패하면 Warning이나 Error를
// 남긴다.
//
// 사용 예:
//   MakePrefabOptions options = ReadMakePrefabOptions(context.settings);
//   ...
//   WriteMakePrefabOptions(context.settings, platform::PhysicalFileSystem(), options);
void WriteMakePrefabOptions(config::ConfigContext* settings, platform::FileSystem& files,
                            const MakePrefabOptions& options) noexcept;

} // namespace rocks::editor
