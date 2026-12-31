#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// 먼저 구울 할당을 worker에 알리는 확장 명령이다(Docs/Design/Ignis 14.20.3절). 화면에 보이는
// 물체부터 굽게 한다. 순서만 정하므로 결과는 같다.
namespace rocks::ignis {

inline constexpr StringView BakePriorityCommandName = "ignis.priority";

// 할당 번호(BakeScene::allocations)의 목록을 명령의 글자로 만든다. 중요한 것부터다.
// 예: {12, 7, 3} → "12 7 3". 빈 목록은 빈 글자다(번호 순서로 돌아간다).
//
// 실패: OutOfMemory.
ROCKS_IGNISCORE_API Result<String> FormatBakePriority(Span<const uint32> allocations,
                                                      Allocator& allocator) noexcept;

// FormatBakePriority의 글자를 읽어 out을 바꾼다. 번호가 장면 안인지는 보지 않는다.
//
// 실패: InvalidArgument(번호와 빈칸 하나씩이 아님), OutOfMemory. 실패하면 out은 그대로다.
ROCKS_IGNISCORE_API Result<void> ParseBakePriority(StringView text, Array<uint32>& out) noexcept;

} // namespace rocks::ignis
