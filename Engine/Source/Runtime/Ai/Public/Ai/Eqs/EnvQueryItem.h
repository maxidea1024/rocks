#pragma once

#include <Base/Types.h>

namespace rocks {

// 질의 item 하나다(UE FEnvQueryItem — Docs/Design/AiRuntime 11.2절). dataOffset은 결과 raw 자료 안
// 값의 위치이고, 버린 item은 discarded다.
//
// 순서(UE operator<): 유효한 것이 크고, 점수가 다르면 점수, 같으면 dataOffset이 큰 것이 크다.
// 결과는 큰 것부터 놓인다(UE TGreater — 점수가 같으면 나중에 만든 item이 앞).
//
// 사용 예:
//   EnvQueryItem item(offset);
//   item.score = 0.5f;
//   const bool better = other < item;
struct EnvQueryItem {
    EnvQueryItem() noexcept = default;

    explicit EnvQueryItem(int32 offset) noexcept : dataOffset(offset) {
    }

    bool IsValid() const noexcept {
        return dataOffset >= 0 && !discarded;
    }

    void Discard() noexcept {
        discarded = true;
    }

    friend bool operator<(const EnvQueryItem& a, const EnvQueryItem& b) noexcept {
        if (a.IsValid() != b.IsValid()) {
            return !a.IsValid();
        }

        return a.score != b.score ? a.score < b.score : a.dataOffset < b.dataOffset;
    }

    float score = 0.0f;
    int32 dataOffset = -1;
    bool discarded = false;
};

} // namespace rocks
