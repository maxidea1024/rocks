#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// toon profile atlas GPU 시험이다(Docs/Design/ToonShading 5절 TO2). 확인:
// - slice마다 앞 다섯 행이 CPU가 만든 값과 bit까지 같다.
// - 패턴 타일이 고른 밉의 texel과 같고, 바깥 1 texel이 반대쪽 값이다(이어진 타일).
// - texture가 없는 패턴은 세기와 타일이 0이고, 패턴이 하나도 없으면 업로드만으로 같은 atlas가 된다.
// 실패 수를 돌려준다(진단은 stdout).
rocks::uint32 RunToonProfileAtlasChecks(const char* name, rocks::graphics::Device& device,
                                        rocks::Allocator& allocator) noexcept;

} // namespace sandbox
