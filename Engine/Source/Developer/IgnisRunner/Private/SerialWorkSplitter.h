#pragma once

#include <Core/CancelToken.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>

namespace rocks::ignis {

// 부른 스레드에서 차례로 하는 분할이다. 이미 할당으로 나눈 일의 안쪽에 쓴다. 진행은 바깥 분할에
// 센다.
class SerialWorkSplitter final : public BakeWorkSplitter {
public:
    SerialWorkSplitter(BakeWorkSplitter& outer, const CancelToken& cancel) noexcept
        : outer_(&outer), cancel_(&cancel) {
    }

    ErrorCode RunPieces(usize count, Piece piece, const void* body) noexcept override {
        for (usize index = 0; index < count; ++index) {
            if (cancel_->IsCancellationRequested()) {
                return ErrorCode::Cancelled;
            }

            if (const ErrorCode error = piece(body, index); error != ErrorCode::None) {
                return error;
            }
        }

        return ErrorCode::None;
    }

    void AddProgress(uint64 work) noexcept override {
        outer_->AddProgress(work);
    }

private:
    BakeWorkSplitter* outer_;
    const CancelToken* cancel_;
};

} // namespace rocks::ignis
