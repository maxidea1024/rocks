#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>

// 장면 velocity readback이다(Docs/Design/Renderer 54.1절 5). 장면 velocity는 OpenGL ES에서
// RG16Float, 나머지에서 RGBA16Float라, 시험은 화면 이동(xy)과 깊이 비·표시(zw)를 따로 받는다.
//
// 사용 예:
//   Array<uint8> motion(allocator);
//   if (!ReadSceneVelocity(device, handles, exported, pixels, motion)) { ... }
namespace sandbox {

// 장면 velocity를 읽어 화소마다 half 둘(xy)을 motion에 둔다. depth가 있으면 half 둘(깊이 비, 화소
// 표시)을 담고, 형식에 그 칸이 없으면 비운다. 실패: handle이 null이거나 준비되지 않음, 읽기 실패,
// 할당 실패.
bool ReadSceneVelocity(rocks::graphics::Device& device, rocks::render::RenderHandleTable& handles,
                       rocks::render::RenderHandle velocity, rocks::usize pixels,
                       rocks::Array<rocks::uint8>& motion,
                       rocks::Array<rocks::uint8>* depth = nullptr) noexcept;

// 형식이 format인 velocity 값을 앞의 xy half만 남기고 줄인다(MSAA 펼치기처럼 따로 읽은 값). 크기가
// 화소의 배수가 아니면 false다.
bool KeepVelocityMotion(rocks::graphics::PixelFormat format,
                        rocks::Array<rocks::uint8>& bytes) noexcept;

// 장면 velocity 한 화소의 byte 수다.
rocks::usize SceneVelocityPixelBytes(const rocks::graphics::Device& device) noexcept;

} // namespace sandbox
