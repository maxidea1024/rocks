#pragma once

#include <Core/Containers/Array.h>

namespace rocks::animation_detail {

// 검사가 찾은 문제를 받는다. 첫 문제는 늘 갖고, 목록이 있으면 모두를 거기에 더한다. 검사하는 쪽은
// 문제를 찾아도 멈추지 않는다. 그래서 첫 문제 하나만 돌려주는 함수와 모두를 모으는 함수가 같은
// 규칙을 같은 차례로 본다.
//
// Diagnostic은 기본 생성되고 ErrorCode error를 갖는다.
//
// 사용 예:
//   IssueSink<ClipDiagnostic> issues;
//   CheckClipEvents(events, rules, issues);
//   return issues.First(failure);
template <class Diagnostic>
class IssueSink {
public:
    // all은 이 객체보다 오래 살아야 한다. null이면 첫 문제만 갖는다.
    explicit IssueSink(Array<Diagnostic>* all = nullptr) noexcept : all_(all) {
    }

    void Add(const Diagnostic& diagnostic) noexcept {
        KeepFirst(diagnostic);
        if (all_ == nullptr || failure_ != ErrorCode::None) {
            return;
        }

        if (auto added = all_->TryPushBack(diagnostic); !added) {
            failure_ = added.Error();
        }
    }

    // 규칙 위반이 아니라 검사를 하지 못한 것이다(할당 실패). 목록에는 넣지 않는다.
    void Fail(ErrorCode error) noexcept {
        Diagnostic diagnostic;
        diagnostic.error = error;
        KeepFirst(diagnostic);
        if (failure_ == ErrorCode::None) {
            failure_ = error;
        }
    }

    bool KeepsAll() const noexcept {
        return all_ != nullptr;
    }

    // 첫 문제나 실패다. 있으면 out(null이 아니면)에 쓰고 그 오류로 실패한다.
    Result<void> First(Diagnostic* out) const noexcept {
        if (!hasFirst_) {
            return Result<void>::Success();
        }

        if (out != nullptr) {
            *out = first_;
        }

        return Result<void>::Failure(first_.error);
    }

    // 검사나 목록에 더하기가 실패했으면 그 오류, 아니면 None이다. 문제가 있는 것은 실패가 아니다.
    ErrorCode Failure() const noexcept {
        return failure_;
    }

private:
    void KeepFirst(const Diagnostic& diagnostic) noexcept {
        if (!hasFirst_) {
            hasFirst_ = true;
            first_ = diagnostic;
        }
    }

    Array<Diagnostic>* all_ = nullptr;
    Diagnostic first_;
    bool hasFirst_ = false;
    ErrorCode failure_ = ErrorCode::None;
};

} // namespace rocks::animation_detail
