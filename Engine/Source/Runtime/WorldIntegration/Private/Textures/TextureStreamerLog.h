#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// 텍스처 스트리밍의 게임 lane 쪽 로그다. TextureStreamer의 구현이 파일 여럿이라 함께 쓴다.
inline constexpr LogCategory LogTextureStreamer{"WorldIntegration.TextureStreamer"};

} // namespace rocks
