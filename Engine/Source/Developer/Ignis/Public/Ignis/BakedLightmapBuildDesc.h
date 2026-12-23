#pragma once

#include <Core/Text/StringView.h>
#include <Core/CancelToken.h>

namespace rocks {

struct BakeExtractResult;
struct BakeWorkerRunResult;
class WorkerScheduler;

// 구운 할당 파일을 atlas로 모으는 입력이다. 가리키는 것은 BakedLightmapBuilder를 다 쓸 때까지 산다.
struct BakedLightmapBuildDesc {
    // 굽기에 쓴 추출 결과다.
    const BakeExtractResult* extracted = nullptr;
    // status가 Ok인 worker 결과와 그 결과 폴더다.
    const BakeWorkerRunResult* run = nullptr;
    StringView outDirectory;
    // null이면 차례로 한다. 결과는 같다.
    WorkerScheduler* scheduler = nullptr;
    CancelToken cancel;
    // 한 번에 만드는 atlas들의 texel 합이 이것을 넘지 않게 나눈다. 이보다 큰 atlas는 하나씩 만든다.
    // texel마다 40 byte쯤 쓴다. 결과는 같다.
    uint64 maxTexelsPerStep = 16ull << 20;
};

} // namespace rocks
