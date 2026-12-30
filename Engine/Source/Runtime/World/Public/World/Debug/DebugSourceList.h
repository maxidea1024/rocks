#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

// 디버그 표시 공급자의 목록이다(LineBatchSubsystem·DebugTextSubsystem). 더한 차례로 부르고, 부르는
// 동안에는 바꾸지 못한다. 공급자는 빌려 쥔다.
template <class Source>
class DebugSourceList {
public:
    explicit DebugSourceList(Allocator& allocator) noexcept : sources_(allocator) {
    }

    // 오류: 이미 있음(AlreadyExists), 부르는 중(WrongContext), 할당 실패(OutOfMemory).
    Result<void> Add(Source& source) noexcept {
        if (visiting_) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        return Find(source) < sources_.Size() ? Result<void>::Failure(ErrorCode::AlreadyExists)
                                              : sources_.TryPushBack(&source);
    }

    // 오류: 없음(NotFound), 부르는 중(WrongContext).
    Result<void> Remove(Source& source) noexcept {
        if (visiting_) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const usize index = Find(source);
        return index < sources_.Size() ? sources_.TryRemoveAt(index)
                                       : Result<void>::Failure(ErrorCode::NotFound);
    }

    // 더한 차례로 visit(source)를 부른다.
    template <class Visit>
    void ForEach(Visit&& visit) noexcept {
        visiting_ = true;
        for (Source* source : sources_) {
            visit(*source);
        }

        visiting_ = false;
    }

private:
    // source의 자리다(없으면 크기).
    usize Find(const Source& source) const noexcept {
        usize index = 0;
        while (index < sources_.Size() && sources_[index] != &source) {
            ++index;
        }

        return index;
    }

    Array<Source*> sources_;
    bool visiting_ = false;
};

} // namespace rocks
