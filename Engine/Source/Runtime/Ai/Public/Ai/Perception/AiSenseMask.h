#pragma once

#include <Ai/Perception/AiSenseId.h>
#include <Base/Types.h>

namespace rocks {

// 감각 종류 집합이다(UE FPerceptionChannelAllowList — Docs/Design/AiRuntime 9.8절). listener가 받는
// 감각과 원천이 등록된 감각을 bit로 둔다. MaxAiSenses 밖 번호는 받지 않는다(Accept는 무시, 묻기는
// 거짓).
//
// 사용 예:
//   AiSenseMask mask;
//   mask.Accept(hearing);
//   if (mask.ShouldRespondTo(hearing)) { ... }
struct AiSenseMask {
    uint32 bits = 0;

    void Accept(AiSenseId sense) noexcept {
        if (sense < MaxAiSenses) {
            bits |= 1u << sense;
        }
    }

    void FilterOut(AiSenseId sense) noexcept {
        if (sense < MaxAiSenses) {
            bits &= ~(1u << sense);
        }
    }

    bool ShouldRespondTo(AiSenseId sense) const noexcept {
        return sense < MaxAiSenses && (bits & (1u << sense)) != 0;
    }

    void Clear() noexcept {
        bits = 0;
    }

    bool IsEmpty() const noexcept {
        return bits == 0;
    }

    bool operator==(const AiSenseMask& other) const noexcept {
        return bits == other.bits;
    }
};

} // namespace rocks
