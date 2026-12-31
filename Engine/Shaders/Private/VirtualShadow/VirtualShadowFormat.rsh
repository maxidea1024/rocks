// 이 형식이 가상 그림자의 풀에 그리는가다(Docs/Design/VirtualShadows 결정 VSD2·VSD5). C++의 같은 조건은
// RendererShaders의 polyte::FormatHasVirtualShadows다. 다른 형식에서는 그림자 셰이더가 풀의 자원을 선언하지 않는다.
#pragma once

#if (defined(ROCKS_BACKEND_D3D12) || defined(ROCKS_BACKEND_VULKAN)) && ROCKS_FEATURE_PIXEL_STORAGE
#define VIRTUAL_SHADOW_POOL_FORMAT 1
#else
#define VIRTUAL_SHADOW_POOL_FORMAT 0
#endif
