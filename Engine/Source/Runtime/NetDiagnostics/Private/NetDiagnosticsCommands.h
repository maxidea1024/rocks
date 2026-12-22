#pragma once

#include <Config/CVarCommand.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// NetDiagnostics를 대상으로 도는 콘솔 명령과 net.capture.* 설정이다.
namespace rocks::net::net_diagnostics_detail {

Span<cvar::ConsoleCommand* const> Commands() noexcept;

// 설정 문맥이 묶인 스레드에서만 부른다.
StringView CaptureDirectorySetting() noexcept;
uint32 MaxDumpsSetting() noexcept;

} // namespace rocks::net::net_diagnostics_detail
