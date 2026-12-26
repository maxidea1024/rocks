#pragma once

namespace rocks::detail {

// 항목의 함수가 불릴 수 있는 구간이다. 있는 동안 flag가 참이고, 겹쳐도 된다.
class DebuggerRunScope {
public:
    explicit DebuggerRunScope(bool& flag) noexcept : flag_(flag), previous_(flag) {
        flag_ = true;
    }

    ~DebuggerRunScope() {
        flag_ = previous_;
    }

    DebuggerRunScope(const DebuggerRunScope&) = delete;
    DebuggerRunScope& operator=(const DebuggerRunScope&) = delete;

private:
    bool& flag_;
    bool previous_;
};

} // namespace rocks::detail
