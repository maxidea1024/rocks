#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 파이프라인 만들기 기록의 설정이다(Docs/Design/PipelinePrewarm 4.2절·4.4절). 게임 lane이 CVar에서
// 읽어 프레임 packet에 싣고, 렌더 lane이 PipelineCreationLog::ApplySettings로 넘긴다.
struct PipelineCreationSettings {
    // render.pipeline.hitch_threshold_ms다. 렌더 lane이 이 시간(ms) 이상 막히면 경고한다. 0이면
    // 경고하지 않는다.
    uint32 hitchThresholdMs = 20;
    // render.pipeline.report다. 거짓에서 참으로 바뀌면 지금까지의 기록을 한 번 적는다.
    bool report = false;
};

} // namespace rocks::render
