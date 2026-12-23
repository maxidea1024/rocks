#pragma once

#include <AssetCommandlets/ContinueCommand.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::commandlet_host {

// 프로젝트의 `Config/Engine.json5`으로 settings의 Project 층(태그 Engine.json5)을 바꾸고 Sync한다
// (Docs/Design/PhysicsModule 7.1.30절 PH6e3c). 명령이 실행 중 장면과 같은 프로젝트 설정을 읽는다.
// 파일이 없으면 그 층을 비운다. 같은 문맥으로 앞서 연 프로젝트의 값이 남지 않는다.
//
// 입력 거부, Sync가 남긴 Error 진단, 넘쳐서 저장되지 않은 진단은 명령 실패다. 첫 Error 진단을 줄로
// 쓴다. Warning 진단은 경고 줄로 남기고 계속한다. command는 줄 앞에 쓰는 명령 이름이다.
//
// 반환: 계속하면 ContinueCommand, 아니면 명령의 종료 코드. 오류: 할당 실패, 출력 실패.
//
// 예:
//   auto applied = ApplyProjectEngineSettings(output, allocator, "asset-cook", *command.settings,
//                                             files, session.layout.ConfigDirectory());
//   if (!applied || applied.Value() != ContinueCommand) { return applied; }
ROCKS_ASSETCOMMANDLETS_API Result<int32>
ApplyProjectEngineSettings(CommandletOutput& output, Allocator& allocator, StringView command,
                           config::ConfigContext& settings, platform::FileSystem& files,
                           StringView configDirectory) noexcept;

} // namespace rocks::commandlet_host
