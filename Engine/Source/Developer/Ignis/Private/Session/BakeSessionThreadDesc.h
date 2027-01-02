#pragma once

#include <Ignis/BakeWorkerRunDesc.h>

namespace rocks {

struct BakeExtractResult;
class WorkerScheduler;

} // namespace rocks

namespace rocks::bake_session {

// 가리키는 것은 스레드가 끝날 때까지 산다.
struct BakeSessionThreadDesc {
    const BakeExtractResult* extracted = nullptr;
    // cancel은 atlas를 만드는 동안에도 본다.
    BakeWorkerRunDesc worker;
    // null이면 atlas를 차례로 만든다.
    WorkerScheduler* scheduler = nullptr;
    // Phase가 Done이 되기 바로 앞에 부른다(LightBakeRequest의 같은 이름).
    void (*bakeThreadEnding)(void* context) noexcept = nullptr;
    void* bakeThreadEndingContext = nullptr;
};

} // namespace rocks::bake_session
