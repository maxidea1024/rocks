#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Projects/ProjectPluginSet.h>

namespace rocks {

class ProjectLayout;

} // namespace rocks

// 플러그인 콘텐츠 폴더의 공용 규칙이다(Docs/Design/AssetSystem 4.8절).
namespace rocks::asset_database_detail {

// 플러그인 폴더 안의 콘텐츠 폴더 이름이다.
inline constexpr StringView PluginContentFolder = "Content";

// folder(플러그인 폴더) 아래에 `Content` 폴더가 있는지다. scratch는 경로를 만드는 저장소다. 오류:
// 할당 실패, 없는 것이 아닌 파일 시스템 오류.
Result<bool> HasPluginContent(Allocator& scratch, StringView folder) noexcept;

// layout의 프로젝트 기술자와 플러그인을 읽는다(엔진 전용 배치는 프로젝트가 없는 것이다). 오류:
// ProjectPluginSet::Load와 같다.
Result<void> LoadLayoutPlugins(const ProjectLayout& layout, ProjectPluginSet& plugins) noexcept;

// plugins의 실패 이유를 text로 옮기고 error를 돌려준다. 할당 실패(error나 복사)면 text를 비우고
// OutOfMemory다.
Result<void> CopyPluginError(ErrorCode error, const ProjectPluginSet& plugins,
                             String& text) noexcept;

// text를 `<path>: <reason>`으로 바꾸고 error를 돌려준다. 할당 실패(error나 문장 만들기)면 text를
// 비우고 OutOfMemory다.
Result<void> FailWithPath(String& text, ErrorCode error, StringView path,
                          StringView reason) noexcept;

} // namespace rocks::asset_database_detail
