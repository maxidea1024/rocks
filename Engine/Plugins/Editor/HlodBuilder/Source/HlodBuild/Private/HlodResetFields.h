#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::hlod_build {

// 대신에 뜻이 없거나 옮기면 화면이 틀려 기본값으로 두는 필드다(Docs/Design/Hlod 4.2절 1). 이 값이
// 달라도 같은 묶음에 든다.
Span<const StringView> HlodResetFields() noexcept;

// 인스턴스 클래스에만 있는 그런 필드다.
Span<const StringView> HlodInstanceResetFields() noexcept;

// 스플라인 메시 클래스에만 있는 그런 필드다.
Span<const StringView> HlodSplineResetFields() noexcept;

} // namespace rocks::hlod_build
