#pragma once

#include <Graphics/DeviceCaps.h>
#include <Graphics/DeviceTypes.h>

// 렌더 타깃 없는 패스(PassDesc::emptyExtent)의 규칙이다. 장치 구현과 렌더 그래프가 같은 규칙으로
// 거른다.
namespace rocks::graphics {

// extent로 렌더 타깃 없는 패스를 열 수 있는지 본다. extent가 0이면 그런 패스가 아니므로 성공이다.
// hasAttachments는 색이나 깊이 attachment가 있는가다.
//
// 실패하면 detail에 이유(정적 문자열)를 넣는다. 성공이면 detail은 그대로다.
// - InvalidArgument: attachment와 함께 정했거나, 한 변만 0이다.
// - Unsupported: 장치가 지원하지 않거나(DeviceLimits::emptyPassExtent가 0) 한도보다 크다.
//
// 사용 예:
//   const char* detail = nullptr;
//   auto checked = CheckEmptyPass(device.Caps().limits, {2048, 2048}, false, detail);
ROCKS_GRAPHICS_API Result<void> CheckEmptyPass(const DeviceLimits& limits, const PassExtent& extent,
                                               bool hasAttachments, const char*& detail) noexcept;

} // namespace rocks::graphics
