#pragma once

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/StringView.h>
#include <Progress/ProgressTypes.h>

namespace rocks {

class ChildControlSender;

// worker의 일이 이 시간 동안 나아가지 않으면 멈춘 것으로 보고 끝낸다(Docs/Design/Ignis 14.10.12절).
inline constexpr uint32 DefaultBakeWorkerStallMilliseconds = 120'000;

// 굽기 worker를 한 번 돌리는 입력이다. 가리키는 것은 호출 동안만 쓴다.
struct BakeWorkerRunDesc {
    // WriteBakeScene이 쓴 장면 파일과 그 revision이다.
    StringView scenePath;
    ContentHash sceneRevision;
    // 결과 폴더다. 같은 조건의 단위 파일이 있으면 이어서 계산한다.
    StringView outDirectory;
    // 0이면 논리 프로세서 수다.
    uint32 threads = 0;
    // 0이면 물리 메모리의 절반이다(LightBakeWorldSettings::cpuMemoryBudgetMiB).
    uint32 memoryBudgetMiB = 0;
    // worker의 진행을 이 작업의 하위 작업으로 보인다.
    ProgressTaskId parent = NoProgressTask;
    CancelToken cancel;
    uint32 stallLimitMilliseconds = DefaultBakeWorkerStallMilliseconds;
    // 취소를 요청한 뒤 worker가 스스로 끝나기를 기다리는 시간(ms)이다. 넘으면 강제로 끝낸다. 끝난
    // 단위 파일은 남으므로 다시 구우면 이어진다.
    uint32 cancelGraceMilliseconds = DefaultChildCancelGraceMilliseconds;
    // 참이면 worker가 굽는 중의 라이트맵을 outDirectory 아래 preview 폴더에 쓰고 사건으로 알린다
    // (IgnisCore/Preview/BakePreviewEvent.h). 받은 쪽이 파일을 지운다.
    bool preview = false;
    // worker의 확장 사건을 받는다(선택 — ChildProgressReaderDesc의 같은 이름). RunBakeWorker를 부른
    // 스레드에서 부른다.
    ProgressExtensionHandler extension = nullptr;
    void* extensionContext = nullptr;
    // worker에 보낼 확장 명령이다(선택 — IgnisCore/Preview/BakePriority.h).
    ChildControlSender* control = nullptr;
    // 비어 있으면 이 실행 파일 옆에서 IgnisWorker를 찾는다.
    StringView workerPath;
    // 명령줄 끝에 더 붙일 인자다(시험용).
    Span<const StringView> extraArguments;
};

} // namespace rocks
