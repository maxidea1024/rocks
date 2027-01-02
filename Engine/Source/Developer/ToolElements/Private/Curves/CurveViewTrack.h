#pragma once

#include "../Editing/OverlappedKeys.h"
#include "CurveKeyDrag.h"
#include "CurveTangentHandles.h"

#include <Core/Math/MathUtility.h>
#include <ToolElements/Curves/CurveView.h>

namespace rocks::ui {

// 값 범위가 이보다 좁으면 평평한 곡선으로 보고 0–1의 가운데에 둔다(UE KINDA_SMALL_NUMBER).
inline constexpr double CurveFlatRange = 1.0e-4;
// 칸을 나눈 보기에서 칸 하나의 격자 칸 수다(UE).
inline constexpr int32 CurveLaneDivisions = 4;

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
        const usize at = FirstKeyFrom(time - KeyOverlapTime);
        return at < keys.Size() && keys[at].time <= time + KeyOverlapTime ? at : keys.Size();
    }

    bool HasKeyAt(double time) const noexcept {
        return FindKeyAt(time) != keys.Size();
    }

    CurveId id = CurveId::None;
    CurveSource* source = nullptr;
    // 더한 순서다. Stacked의 칸 번호다.
    usize lane = 0;
    // 0–1로 맞추는 값 범위다(길이가 0이 아니다). rangeKnown이 거짓이면 다시 잰다.
    Interval<double> range{0, 1};
    bool rangeKnown = false;
    // 누른 자리의 값이다. 끌기는 여기서 잰다.
    double pressValue = 0;
    // 마지막으로 읽은 소스의 값이다.
    uint64 revision = 0;
    bool read = false;
    // 시간 순서의 키다.
    Array<CurveKeyView> keys;
    // 보이는 범위의 꺾은선(요소 로컬 픽셀)이다. sampled가 거짓이면 다시 만든다.
    Array<Vec2> points;
    bool sampled = false;
};

// 보이는 접선 손잡이마다 callback(키, 쪽, 키 픽셀, 손잡이 픽셀)을 부른다. 그리기와 hit가 같은 것을
// 쓴다. 화면 밖 키의 손잡이는 길이만큼까지만 본다(UE처럼 가중 접선의 긴 손잡이도 그 키가 보일 때만
// 나온다).
template <typename Callback>
void CurveView::ForEachHandle(const Track& track, Callback&& callback) const noexcept {
    if (tangentVisibility_ == CurveTangentVisibility::None ||
        (tangentVisibility_ == CurveTangentVisibility::Selected && selection_.IsEmpty())) {
        return;
    }

    const CurveSpace space = SpaceOf(track);
    const double reach = static_cast<double>(CurveHandleLength) / space.PixelsPerTime();
    constexpr CurveKeyPart sides[] = {CurveKeyPart::Arrive, CurveKeyPart::Leave};
    bool shown = false;
    Vec2 previous{};
    for (usize i = track.FirstKeyFrom(space.Time().min - reach);
         i < track.keys.Size() && track.keys[i].time <= space.Time().max + reach; ++i) {
        const CurveKeyView& key = track.keys[i];
        const bool selected = selection_.ContainsKey(track.id, key.handle);
        if ((tangentVisibility_ == CurveTangentVisibility::Selected && !selected) ||
            (tangentVisibility_ == CurveTangentVisibility::User &&
             key.shape.tangentMode == CurveTangentMode::Auto)) {
            continue;
        }

        // 같은 픽셀에 몰린 키는 하나만 보인다(고른 키는 모두).
        const Vec2 at = space.ToPixel(key.time, key.value);
        if (shown && !selected && math::Abs(at.x - previous.x) < 1 &&
            math::Abs(at.y - previous.y) < 1) {
            continue;
        }

        shown = true;
        previous = at;
        for (const CurveKeyPart side : sides) {
            if (HasCurveHandle(track.keys.View(), i, side)) {
                callback(key, side, at, at + CurveHandleOffset(space, key.shape, side));
            }
        }
    }
}

} // namespace rocks::ui
