#pragma once

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Backend/BakeBackendKind.h>
#include <IgnisRunner/BakeRunHooks.h>
#include <Platform/Atomics.h>

namespace rocks {
class ProgressTaskHandle;
} // namespace rocks

namespace rocks::ignis {

class BakePreviewLink;

// 굽기 한 번의 입력이다(Docs/Design/Ignis 14.10.12절). 가리키는 것은 RunBake보다 오래 살아야 한다.
struct BakeRunDesc {
    // WriteBakeScene이 쓴 장면 파일이다.
    StringView scenePath;
    // 결과 폴더다. 없으면 만든다. 같은 조건의 단위 파일이 있으면 이어서 계산한다.
    StringView outDirectory;
    BakeBackendKind backend = BakeBackendKind::Cpu;
    // 계산하는 스레드 수다(부른 스레드 포함). 0이면 논리 프로세서 수다. 결과는 같다.
    uint32 threads = 0;
    // 메모리 상한이다. 0이면 물리 메모리의 절반이다.
    uint64 memoryBudgetBytes = 0;
    CancelToken cancel;
    // 진행을 보고할 작업이다(없으면 nullptr). 양은 texel × 표본 수다.
    const ProgressTaskHandle* task = nullptr;
    // 일이 나아갈 때마다 올리는 수다(ReadBakeScene과 CpuBackendOptions의 workCounter, 단위 파일).
    // 없으면 nullptr다.
    platform::Atomic<uint64>* workCounter = nullptr;
    // 진행 중 미리보기를 받을 곳이다(Docs/Design/Ignis 14.20.3절). nullptr이면 미리보기를 만들지
    // 않는다. 결과는 같고, 적은 표본으로 모두를 먼저 한 번 굽는 만큼 더 걸린다.
    BakePreviewLink* preview = nullptr;
    BakeRunHooks hooks;
};

} // namespace rocks::ignis
