#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 서버의 용량을 재는 --sweep이다(Docs/Design/GameNetworking 7.59절). 종료 코드를 돌려준다.
int RunSweepMain(rocks::Span<const rocks::StringView> arguments) noexcept;
