#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

// 글리프 cache 진단 콘솔 명령이다(Docs/Design/Font 13.3절). 프로세스의 모든 FontText에 닿아야
// 하므로 명령은 대상을 묶지 않고 요청 횟수만 올린다. FontText는 BeginFrame에서 자기가 본 횟수와
// 견준다(UE 전역 bool은 처음 본 cache가 꺼서 나머지 cache에 닿지 않는다).
// - ui.font.flush_cache(UE Slate.FlushFontCache): 다음 프레임 경계에서 글리프 cache를 비운다.
// - ui.font.dump_cache_stats(UE Slate.DumpFontCacheStats): 다음 프레임 경계에서 cache 내용을 Info
//   로그로 남긴다.
namespace rocks::ui {

// 프로세스가 시작한 뒤 명령을 실행한 횟수다.
struct FontCacheRequests {
    uint64 flushes = 0;
    uint64 statDumps = 0;
};

FontCacheRequests ReadFontCacheRequests() noexcept;

// 명령 둘을 등록한다(RegisterUiFontSettings가 부른다). 같은 문맥에 다시 부르면 멱등이다.
Result<void> RegisterFontCacheCommands(config::ConfigContext& context) noexcept;

} // namespace rocks::ui
