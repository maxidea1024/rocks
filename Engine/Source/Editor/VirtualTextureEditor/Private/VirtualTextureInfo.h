#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <RenderData/RuntimeVirtualTextureValues.h>

namespace rocks::graphics {

class Device;

} // namespace rocks::graphics

namespace rocks::render {

struct RuntimeVirtualTextureLayout;

} // namespace rocks::render

namespace rocks::editor {

// 런타임 가상 텍스처의 값에서 나오는 것을 속성 창에 적는
// 글이다(Docs/Design/VirtualTexture 9.1.2절). 모두 정사각형 볼륨으로 센다. 볼륨이 길쭉하면 짧은
// 쪽이 줄어든다. values는 CheckRuntimeVirtualTexture를 지나야 한다.

// 긴 쪽의 texel 수다. 1024 이상이면 1024로 나눈 단위로 적는다.
// 예: 256칸에 256 texel이면 "64 KiTexels"다.
Text VirtualTextureSizeText(const RuntimeVirtualTextureValues& values) noexcept;

// 페이지 테이블 텍스처의 긴 쪽과 메모리다(모든 mip). 예: "256 (341.4 KB)". adaptive면 전체의 타일
// 수가 아니라 나눠 쓰는 텍스처의 크기다.
Text VirtualTexturePageTableText(const RuntimeVirtualTextureValues& values) noexcept;

// 종류가 정했거나 사용자가 정한 우선순위의 이름이다. 오류: 열거자의 표시 이름을 만들지 못함.
Result<Text> VirtualTexturePriorityText(const RuntimeVirtualTextureValues& values) noexcept;

// 층마다의 형식을 쉼표로 이은 글이다. 예: "BC3UnormSrgb, BC3Unorm". 오류: 할당 실패.
Result<Text> VirtualTextureLayersText(const render::RuntimeVirtualTextureLayout& layout) noexcept;

// 모든 level의 타일을 담을 때의 크기다(테두리 포함). layout은 이 장치가 values에 고른 것이다.
Text VirtualTextureMemoryText(const RuntimeVirtualTextureValues& values,
                              const render::RuntimeVirtualTextureLayout& layout) noexcept;

// 바이트 수의 글이다. KB부터 TB까지 소수 한 자리로 적는다. KB는 올림한다.
Text VirtualTextureByteText(uint64 bytes) noexcept;

} // namespace rocks::editor
