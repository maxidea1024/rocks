#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 굽기 실패(IGN017)의 사유다(진단의 detail — Docs/Design/Ignis 14.10.12절). 진단 파일에 남으므로
// 값을 바꾸지 않는다.
enum class BakeWorkerFailure : uint8 {
    // worker가 정상으로 끝나지 않았다. values[0]은 종료 코드다.
    Exited = 1,
    // 일이 나아가지 않아 부모가 끝냈다. values[0]은 기다린 시간(ms)이다.
    Stalled = 2,
    // worker 실행 파일이 없거나 시작하지 못했다.
    NotStarted = 3,
    // 정상으로 끝났다는데 결과 파일이 없거나 읽을 수 없다.
    ResultUnreadable = 4,
    // 장면 파일을 읽지 못했다. values[0]은 ErrorCode다.
    SceneUnreadable = 5,
    // 계산이 실패했다. values[0]은 ErrorCode다.
    ComputeFailed = 6,
    // 결과 폴더에 쓰지 못했다. values[0]은 ErrorCode다.
    WriteFailed = 7,
};

// 진단 문구에 쓰는 사유다(정적 문자열).
constexpr const char* BakeWorkerFailureText(BakeWorkerFailure failure) noexcept {
    switch (failure) {
    case BakeWorkerFailure::Exited:
        return "the worker exited abnormally";
    case BakeWorkerFailure::Stalled:
        return "the worker stopped making progress";
    case BakeWorkerFailure::NotStarted:
        return "the worker could not be started";
    case BakeWorkerFailure::ResultUnreadable:
        return "the result file is missing or unreadable";
    case BakeWorkerFailure::SceneUnreadable:
        return "the bake scene file is missing or unreadable";
    case BakeWorkerFailure::ComputeFailed:
        return "the computation failed";
    case BakeWorkerFailure::WriteFailed:
        return "the output folder is not writable";
    }

    return "unknown failure";
}

} // namespace rocks::ignis
