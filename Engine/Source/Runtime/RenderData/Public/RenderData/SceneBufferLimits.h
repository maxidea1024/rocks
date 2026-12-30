#pragma once

#include <Base/Types.h>

// 장면 버퍼의 장치 상한이다(Docs/Design/Renderer 55.4절). 렌더러와, 인스턴스를 장치에 맞춰 나누는
// 게임 쪽 시스템이 같은 값을 쓴다.
namespace rocks::render {

// typed 버퍼 하나에 드는 float4 수다. 두 인자는 장치 한도(DeviceLimits의 texelBufferElements와
// bufferBytes)다.
ROCKS_RENDERDATA_API uint32 SceneBufferElementLimit(uint64 texelBufferElements,
                                                    uint64 bufferBytes) noexcept;

// 장면 전체가 담을 수 있는 인스턴스 수다. 정적 메시는 하나, 인스턴스 묶음은 자리마다 하나를 쓴다.
// 렌더러 설정의 상한이 더 작으면 그만큼 덜 들어간다.
//
// 사용 예:
//   const graphics::DeviceLimits& limits = device.Caps().limits;
//   const uint32 most = SceneInstanceLimit(limits.texelBufferElements, limits.bufferBytes);
ROCKS_RENDERDATA_API uint32 SceneInstanceLimit(uint64 texelBufferElements,
                                               uint64 bufferBytes) noexcept;

} // namespace rocks::render
