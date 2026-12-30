#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>
#include <RenderBase/EngineShaderHost.h>

// 장면 lane 경로 시험이다(Docs/Design/Renderer 41.6c절 RS14c). Inline 모드 렌더 lane에 시험
// 처리기(엔진 렌더 자원 + SceneLaneRenderer)를 걸고, 기하 없는 안개 장면을 view 둘(각자 view 출력
// 대상)로 LaneSceneRenderer를 거쳐 두 프레임 그린다. 같은 장치·handle 표에서 RendererGpu를 직접
// 돌린 결과와 byte를 대조한다.
namespace sandbox {

using SceneLaneCheck = void (*)(bool, const char*) noexcept;

// 단언: lane 처리기 통계(그린 프레임 2·실패 0·view 결과 2), 두 view 대상이 같고 지우기 색이 아니다,
// lane 대상 = 직접 경로 대상(byte), 남은 lane 작업·handle 0. device는 호출 스레드가 소유한다.
void RunSceneLaneChecks(const char* name, rocks::graphics::Device& device,
                        rocks::Allocator& allocator, const rocks::render::EngineShaderHost& host,
                        SceneLaneCheck check) noexcept;

} // namespace sandbox
