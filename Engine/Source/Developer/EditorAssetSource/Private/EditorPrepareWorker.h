#pragma once

#include <Core/Error.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>

// 준비 스레드와 그 신호다(Docs/Design/AssetSystem 22.4.2 3·5 — Thread 방식). 원천 상태의 마지막
// 멤버라 가장 먼저 파괴된다: 파괴자가 멈춤을 알리고 join한다(준비 스레드는 원천 패키지 집합을
// 파괴하고 끝난다). 아래 표지는 gate 안에서만 읽고 쓴다.
namespace rocks {

struct EditorPrepareWorker {
    EditorPrepareWorker() noexcept = default;
    // 스레드가 있으면 멈춤을 알리고 join한다(Inline·launcher 시작 실패면 무동작 — 시작 단계 실패는
    // 스레드가 있으므로 join한다).
    ~EditorPrepareWorker() noexcept;
    EditorPrepareWorker(const EditorPrepareWorker&) = delete;
    EditorPrepareWorker& operator=(const EditorPrepareWorker&) = delete;

    platform::Thread thread;
    platform::Mutex gate;
    platform::ConditionVariable changed;
    // 시작 단계(원천 패키지 집합·원천 머리)가 끝났다 — 결과는 startup이다.
    bool started = false;
    ErrorCode startup = ErrorCode::None;
    // 준비 스레드 번호다(started와 함께 쓰고 그 뒤 바뀌지 않는다 — Game은 시작을 기다린 뒤 읽는다).
    uint64 threadId = 0;
    // Game이 일을 넘겼다(준비 스레드가 받으면 내린다).
    bool posted = false;
    // 준비 스레드가 일을 끝냈다(Game이 다음 일을 넘길 때 내린다 — 거두기는 그대로 둔다).
    bool done = false;
    // 끝내라는 요청이다(파괴·Initialize 실패).
    bool stopping = false;
    // Game이 끝나지 않은 일을 기다리는 중이다(세울 때 changed를 알린다 — 시험 지원이 이 표지를 보고
    // gate를 풀어 기다리는 분기를 결정적으로 지난다, 22.4.2 9 AS5f4).
    bool gameWaiting = false;
};

} // namespace rocks
