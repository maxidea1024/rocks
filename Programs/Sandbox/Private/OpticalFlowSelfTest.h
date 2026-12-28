#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 프레임 생성 optical flow의 그림 self-test다(Docs/Design/Renderer 57.5절 FG1b — Sandbox
// --renderer-self-test). 잡음 그림을 정수 픽셀만큼 옮겨 render::OpticalFlow를 프레임마다 돌리고,
// 읽은 움직임이 옮긴 거리와 같은 블록의 몫을 잰다.
// - 처음 여섯 프레임과 다시 시작한 뒤에는 움직임이 모두 0이다.
// - 정지, 작은 이동, 512픽셀에 가까운 이동에서 가장자리를 뺀 블록의 움직임이 정답이다.
// - 다른 그림으로 바뀌면 네 프레임 동안 0이고 그 뒤 다시 따라간다.
// - 블록 검색의 wave 경로와 groupshared 경로가 bit까지 같다.
// - 작은 창·홀수 크기·scRGB 입력이 검증 오류 없이 돈다.
// 프레임 생성을 받지 않는 형식(D3D11·OpenGL ES)은 건너뛴다. 활성 엔진 셰이더 집합
// (shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunOpticalFlowChecks(const char* name, rocks::graphics::Device& device,
                                   rocks::Allocator& allocator) noexcept;

} // namespace sandbox
