#pragma once

#include "CurveKeyDrag.h"

#include <ToolElements/Curves/CurveView.h>

namespace rocks::ui {

// 화면에 더한 곡선 하나다(CurveView만 쓴다).
struct CurveView::Track {
    explicit Track(Allocator& allocator) noexcept : keys(allocator), points(allocator) {
    }

    // time보다 작지 않은 첫 키의 번호다.
    usize FirstKeyFrom(double time) const noexcept {
        usize low = 0;
        usize high = keys.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (keys[middle].time < time) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        return low;
    }

    // time과 겹친 키의 번호다. 없으면 keys.Size()다.
    usize FindKeyAt(double time) const noexcept {
        const usize at = FirstKeyFrom(time - CurveKeyOverlapTime);
        return at < keys.Size() && keys[at].time <= time + CurveKeyOverlapTime ? at : keys.Size();
    }

    bool HasKeyAt(double time) const noexcept {
        return FindKeyAt(time) != keys.Size();
    }

    CurveId id = CurveId::None;
    CurveSource* source = nullptr;
    // 마지막으로 읽은 소스의 값이다.
    uint64 revision = 0;
    bool read = false;
    // 시간 순서의 키다.
    Array<CurveKeyView> keys;
    // 보이는 범위의 꺾은선(요소 로컬 픽셀)이다. sampled가 거짓이면 다시 만든다.
    Array<Vec2> points;
    bool sampled = false;
};

} // namespace rocks::ui
