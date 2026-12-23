#pragma once

#include <IgnisCore/Backend/BakeWorkSplitter.h>

namespace rocks::ignis::test {

// 조각을 부른 스레드에서 차례로 돌리고 진행량을 더한다. isReversed면 뒤에서부터 돌려, 조각의 순서가
// 결과를 바꾸지 않는지 볼 수 있다.
class BakeSerialSplitter final : public BakeWorkSplitter {
public:
    explicit BakeSerialSplitter(bool isReversed = false) noexcept : isReversed_(isReversed) {
    }

    ErrorCode RunPieces(usize count, Piece piece, const void* body) noexcept override {
        for (usize step = 0; step < count; ++step) {
            if (const ErrorCode error = piece(body, isReversed_ ? count - 1 - step : step);
                error != ErrorCode::None) {
                return error;
            }
        }

        return ErrorCode::None;
    }

    void AddProgress(uint64 work) noexcept override {
        work_ += work;
    }

    uint64 Work() const noexcept {
        return work_;
    }

private:
    uint64 work_ = 0;
    bool isReversed_;
};

} // namespace rocks::ignis::test
