#pragma once

#include <Core/Text/StringView.h>

namespace rocks::ignis {

// IgnisWorker --print-version이 표준 출력에 쓰는 줄의 앞부분이다(Docs/Design/Ignis 14.16.4절). 뒤에
// FormatBakeVersion의 글자가 온다.
//
// 예: "ignis-version: cpu 6, post 1, none"
inline constexpr StringView BakeWorkerVersionPrefix = "ignis-version: ";

} // namespace rocks::ignis
