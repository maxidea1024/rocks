#pragma once

#include <Core/Memory/Allocator.h>
#include <Renderer/Upscaler.h>

#include "NvidiaDlssSettings.h"

namespace rocks::dlss {

// 기능 경로(identity.dataPath)에 있는 nvngx_dlss.dll의 파일 버전이다(Docs/Design/Renderer 50.8a절).
// 드라이버가 더 새 DLL로 바꿔 돌리는 것은 알 수 없다. 읽지 못하면 Warning을 남기고 모두 0이다.
//
// 사용 예:
//   caps.version = ReadNvidiaDlssVersion(allocator, identity);   // SDK 310.9.16이면 {310, 9, 16}
render::UpscalerVersion ReadNvidiaDlssVersion(Allocator& allocator,
                                              const NvidiaDlssIdentity& identity) noexcept;

} // namespace rocks::dlss
