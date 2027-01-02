#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 파이프라인 미리 만들기의 설정이다(Docs/Design/PipelinePrewarm 10장). 게임 lane이 CVar에서 읽어
// 프레임 packet에 싣고, 렌더 lane이 PipelineCompiler::ApplySettings로 넘긴다.
struct PipelinePrewarmSettings {
    // render.pipeline_prewarm이다. 끄면 새 요청을 받지 않고, 모두 그릴 때 만든다.
    bool enabled = true;
    // render.pipeline_prewarm.threads다. 0이면 하드웨어 스레드 수에서 정한다. 첫 요청 때의 값을
    // 쓰고, 그 뒤에 바꾼 값은 렌더러를 다시 열 때 쓴다.
    uint32 threads = 0;
    // render.pipeline_prewarm.retry_failed다. 거짓에서 참으로 바뀌면 기억한 실패를 모두 지운다.
    bool retryFailed = false;
    // render.pipeline_prewarm.engine_compute다. 엔진과 플러그인의 compute를 셰이더 집합이 열릴 때
    // 모두 청한다(EngineComputePrewarm). enabled가 거짓이면 이것과 상관없이 청하지 않는다.
    bool engineCompute = true;

    bool operator==(const PipelinePrewarmSettings&) const noexcept = default;
};

} // namespace rocks::render
