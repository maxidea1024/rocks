#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>

namespace rocks {

class TerrainTargetTransfer;

namespace config {

class ConfigContext;

} // namespace config

// 지형과 render target 사이에서 주고받는 콘솔 명령 넷이다(Docs/Design/Terrain 17.6절):
// terrain.render_target.export_heights, import_heights, export_weights, import_weights.
//
// 사용 예:
//   RegisterTerrainTargetCommands(context);          // 모듈의 설정 등록
//   BindTerrainTargetCommands(context, transfer);    // 셸이 붙은 뒤
//   UnbindTerrainTargetCommands(context, transfer);  // transfer를 부수기 전
Result<void> RegisterTerrainTargetCommands(config::ConfigContext& context) noexcept;

// 명령이 요청을 넣을 곳을 묶는다. 묶기 전에 부른 명령은 그렇게 알리고 아무것도 하지 않는다. 게임
// lane에서 부른다. 오류면 하나도 묶이지 않는다.
Result<void> BindTerrainTargetCommands(config::ConfigContext& context,
                                       TerrainTargetTransfer& transfer) noexcept;
void UnbindTerrainTargetCommands(config::ConfigContext& context,
                                 TerrainTargetTransfer& transfer) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
