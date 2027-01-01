#pragma once

#include <Base/Result.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/FrameArena.h>

namespace rocks::render::detail {

// pass 하나가 선언한 자원(또는 view) 번호의 집합이다. pass의 기록 함수는 그리기마다 자원을 여러 번
// 묻고, 메시 pass는 수백 개를 선언한다. 선언 목록을 훑으면 그리기 수 × 선언 수가 되므로 번호마다
// bit 하나를 둔다. 메모리는 프레임 arena의 것이라 소멸자가 없다.
class PassMemberSet {
public:
    // bound보다 작은 번호를 담을 빈 집합으로 만든다. pass를 넣을 때의 자원 수면 충분하다(뒤에 만든
    // 자원은 선언할 수 없다).
    Result<void> Reset(FrameArena& arena, usize bound) noexcept {
        auto words = arena.TryNewArray<uint64>((bound + 63) / 64);
        if (!words) {
            return Result<void>::Failure(words.Error());
        }

        words_ = words.Value().Data();
        wordCount_ = words.Value().Size();
        return Result<void>::Success();
    }

    void Add(uint32 number) noexcept {
        words_[number / 64] |= uint64{1} << (number % 64);
    }

    bool Contains(uint32 number) const noexcept {
        const usize word = number / 64;
        return word < wordCount_ && (words_[word] >> (number % 64) & 1u) != 0;
    }

private:
    uint64* words_ = nullptr;
    usize wordCount_ = 0;
};

} // namespace rocks::render::detail
