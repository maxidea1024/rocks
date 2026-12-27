#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class TerrainEditorWorldService;

namespace editor {

struct ShellCommandletContext;

} // namespace editor

// 창 없이 높이와 weight 파일을 주고받는 명령들이다(Docs/Design/Terrain 8.9.8절 명령줄). 모듈이 셸에
// 등록하고, 사용자는 `RocksStrata <프로젝트> --run=<이름>`으로 부른다. service는 셸의 World
// 서비스에 등록된 것이다. 결과는 종료 코드(0 성공, 1 실패, 2 사용법 오류)이고, 오류는 출력 실패와
// 할당 실패다.
inline constexpr StringView TerrainImportCommandName = "terrain-import";
inline constexpr StringView TerrainExportCommandName = "terrain-export";

// 높이와 weight 파일을 지형의 edit layer에 넣고 레벨을 저장한다. 인자는 TerrainImportOptions다.
Result<int32> RunTerrainImportCommand(TerrainEditorWorldService& service,
                                      editor::ShellCommandletContext& context,
                                      Span<const StringView> args) noexcept;

// 지형의 높이와 weight를 파일로 쓴다. 레벨은 저장하지 않는다. 인자는 TerrainExportOptions다.
Result<int32> RunTerrainExportCommand(TerrainEditorWorldService& service,
                                      editor::ShellCommandletContext& context,
                                      Span<const StringView> args) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
