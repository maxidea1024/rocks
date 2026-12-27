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

// 창 없이 레벨의 grass map을 만드는 명령이다(Docs/Design/Terrain 6.8.2절 "명령 terrain-grass").
// 사용자는 `RocksStrata <프로젝트> --run=terrain-grass --level=/Game/Maps/Alps`로 부른다.
inline constexpr StringView TerrainGrassCommandName = "terrain-grass";

// 레벨을 열어 낡은 grass map을 만들고, 새 map이 있으면 저장한다. 인자는 TerrainGrassOptions다.
// service는 셸의 World 서비스에 등록된 것이다. 결과는 종료 코드(0 성공, 1 실패, 2 사용법 오류)이고,
// 오류는 출력 실패와 할당 실패다.
Result<int32> RunTerrainGrassCommand(TerrainEditorWorldService& service,
                                     editor::ShellCommandletContext& context,
                                     Span<const StringView> args) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
