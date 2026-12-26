#pragma once

#include <Base/Types.h>
#include <StateTree/Debugger/StateTreeTraceLayout.h>

namespace rocks {

// StateTreeRecorder가 남길 것과 메모리 상한이다(Docs/Design/StateTree 14.7절). 상한은 1 이상이다.
struct StateTreeRecorderOptions {
    static constexpr uint32 DefaultEventsPerRun = 65536;
    static constexpr uint32 DefaultTotalEvents = 4194304;
    static constexpr uint32 DefaultRuns = 1024;
    static constexpr usize DefaultTextBytesPerRun = usize{16} * 1024 * 1024;
    static constexpr usize DefaultTotalTextBytes = usize{256} * 1024 * 1024;
    // 실행이 많아도 실행마다 사건은 이만큼, 글은 가장 긴 값 둘만큼 남긴다.
    static constexpr uint32 MinEventsPerRun = 64;
    static constexpr usize MinTextBytesPerRun = 2 * StateTreeTraceLayout::MaxValueBytes;

    // 노드 사건마다 instance 값을 JSON 글로 남긴다. 사건 자체보다 훨씬 비싸다.
    bool recordValues = true;
    // 실행 하나가 가지는 사건 수다. 넘으면 오래된 것부터 버린다.
    uint32 eventsPerRun = DefaultEventsPerRun;
    // 모든 실행의 사건 수다. 실행 수로 똑같이 나눈 몫(MinEventsPerRun 이상)이 eventsPerRun보다
    // 작으면 그 몫을 쓴다.
    uint32 totalEvents = DefaultTotalEvents;
    // 실행 수다. 넘으면 끝난 실행을 오래된 것부터 버린다. 도는 실행은 버리지 않는다.
    uint32 runs = DefaultRuns;
    // 실행 하나가 가지는 글(노드 값의 JSON, event의 태그와 이름)의 byte 수와 모든 실행의 것이다.
    // 사건 수와 같이 나누고, 넘으면 오래된 사건부터 버린다. MinTextBytesPerRun보다 작아지지 않는다.
    usize textBytesPerRun = DefaultTextBytesPerRun;
    usize totalTextBytes = DefaultTotalTextBytes;
};

} // namespace rocks
