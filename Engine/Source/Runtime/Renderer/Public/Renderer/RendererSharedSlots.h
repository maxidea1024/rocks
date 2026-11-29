#pragma once

#include <Core/Result.h>
#include <RenderBase/SharedConstantSlotTable.h>

// 렌더러 공유 상수 slot 등록이다(Docs/Design/Renderer 22.8절). Renderer 모듈 Startup이 호스트
// EngineShaderHost의 표에 부른다.
//
// 사용 예:
//   if (auto registered = render::RegisterRendererSharedConstantSlots(host.SharedConstantSlots());
//   !registered) { ... }
namespace rocks::render {

// View·Scene slot(RendererSharedConstantSlots)을 table에 등록한다. 같은 선언(이름·layout·수명)이
// 이미 있으면(같은 호스트에서 엔진 묶음 재시작) 그대로 쓴다. 표는 선언의 이름·layout을 그대로 들고
// 있으므로 선언은 정적 수명이다(엔진 묶음 모듈은 호스트 수명 동안 언로드되지 않는다). 오류: 표의
// Register 오류(Freeze 뒤 ScopeClosed, 이름이 같고 선언이 다르면 AlreadyExists 등) — Log Error를
// 남긴다.
ROCKS_RENDERER_API Result<void>
RegisterRendererSharedConstantSlots(SharedConstantSlotTable& table) noexcept;

} // namespace rocks::render
