#pragma once

#include <Core/Result.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::terrain {

// 지형 콘솔 변수와 품질 묶음을 context에 등록한다(Docs/Design/Terrain 3.8절). 제품에서는 Terrain
// 모듈의 수명 객체가 RegisterSettings에서 부르므로 따로 부르지 않는다. 모듈 객체 없이 지형을 그리는
// 시험·도구만 직접 부른다(렌더 연결이 있는 지형은 이 콘솔 변수를 읽고, 등록되지 않았으면
// Fatal이다).
//
// 인자: context는 아직 CompleteStartup하지 않은 설정 문맥이다. 영역 terrain은 렌더러 설정이 먼저
// 더했으면 그대로 쓴다. 오류: 콘솔 변수·품질 묶음 등록 오류를 그대로 돌려준다. 예:
//   if (terrain::RegisterTerrainConsoleSettings(context) && context.Sync() &&
//       context.CompleteStartup()) { /* World를 이 문맥으로 만든다 */ }
ROCKS_TERRAIN_API Result<void>
RegisterTerrainConsoleSettings(config::ConfigContext& context) noexcept;

} // namespace rocks::terrain
