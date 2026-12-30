#pragma once

#include <RenderData/RenderRequestSource.h>
#include <RenderData/VirtualTexturePreload.h>

namespace rocks::render {

// 미리 부르기를 끝내는 쪽이 갖는 것이다. NotFound는 볼륨이나 장면이나 렌더러가 사라진 것이다.
using VirtualTexturePreloadSource = RenderRequestSource;

} // namespace rocks::render
