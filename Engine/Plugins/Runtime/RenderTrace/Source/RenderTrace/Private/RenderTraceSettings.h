#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 이 모듈의 CVar를 등록한다. 모듈의 RegisterSettings가 설정 파일을 읽기 전에 부른다. 오류: 등록
// 오류 그대로.
ROCKS_RENDERTRACE_API Result<void>
RegisterRenderTraceSettings(config::ConfigContext& context) noexcept;

// 요청을 받는지다(render_trace.enabled). 설정을 묶지 않은 스레드에서는 기본값(거짓)이다.
ROCKS_RENDERTRACE_API bool ReadRenderTraceEnabled() noexcept;

} // namespace rocks
