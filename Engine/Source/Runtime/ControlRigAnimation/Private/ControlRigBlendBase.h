#pragma once

namespace rocks::detail {

// 가중으로 섞을 때의 바탕이다(Docs/Design/ControlRig 12.2절): 이 잇기가 바꾸기 전의 값. 지금 값이
// 이 잇기가 마지막에 쓴 값과 다르면 남이 바꾼 것이므로 그 값이 새 바탕이다. 앞 프레임의 결과에 또
// 섞으면 가중이 0.5여도 몇 프레임 만에 목표에 닿는다.
template <class Value>
class ControlRigBlendBase {
public:
    const Value& Take(const Value& current) noexcept {
        if (!hasWritten_ || !(current == written_)) {
            base_ = current;
        }

        return base_;
    }

    // written은 쓴 뒤에 다시 읽은 값이어야 한다. 제한이나 정규화가 값을 바꾼다.
    void Remember(const Value& written) noexcept {
        written_ = written;
        hasWritten_ = true;
    }

private:
    Value base_{};
    Value written_{};
    bool hasWritten_ = false;
};

} // namespace rocks::detail
