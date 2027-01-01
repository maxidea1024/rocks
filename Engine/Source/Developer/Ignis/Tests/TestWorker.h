#pragma once

#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

namespace rocks::ignis_extract_test {

// 뒤 스레드에서 body를 한 번 한다. 끝났는지는 IsDone으로 본다. 부수면 기다린다.
//
// 예: TestWorker worker([&]() noexcept { ran = lane.Run(...); });
template <typename Body>
class TestWorker {
public:
    explicit TestWorker(Body body) noexcept : body_(Move(body)) {
        started_ = thread_.Start(&TestWorker::Entry, this) == platform::ThreadStatus::Success;
    }

    ~TestWorker() {
        if (started_) {
            CHECK(thread_.Join() == platform::ThreadStatus::Success);
        }
    }

    TestWorker(const TestWorker&) = delete;
    TestWorker& operator=(const TestWorker&) = delete;

    bool HasStarted() const noexcept {
        return started_;
    }

    bool IsDone() const noexcept {
        return isDone_.template Load<platform::MemoryOrder::Acquire>();
    }

private:
    static void Entry(void* context) noexcept {
        auto& self = *static_cast<TestWorker*>(context);
        self.body_();
        self.isDone_.template Store<platform::MemoryOrder::Release>(true);
    }

    Body body_;
    platform::Atomic<bool> isDone_{false};
    platform::Thread thread_;
    bool started_ = false;
};

} // namespace rocks::ignis_extract_test
