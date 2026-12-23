#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// WorldIntegration CVar를 등록한다(Docs/Design/EngineRuntime 38.7절 — skinned 메시
// `render.skeletal_mesh.lod_bias`·`render.morph_target.max_blend_weight`, 38.12절 LOD 맞추기
// `render.force_lod`, Renderer 51.9.4절 후처리 프로젝트 기본값 `render.default.*`). 모듈
// RegisterSettings가 부르고, 시험은 자기 설정 문맥에 직접 부른다. 같은 문맥에 두 번 불러도
// 된다(같은 핸들 등록은 멱등). 오류: 문맥 등록 오류 그대로. 스레드: 문맥의 게임 lane.
//
// 사용 예:
//   if (auto registered = RegisterWorldIntegrationSettings(context); !registered) { ... }
ROCKS_WORLDINTEGRATION_API Result<void>
RegisterWorldIntegrationSettings(config::ConfigContext& context) noexcept;

} // namespace rocks
