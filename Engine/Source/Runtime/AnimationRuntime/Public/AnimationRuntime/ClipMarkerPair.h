#pragma once

#include <Base/Types.h>

namespace rocks {

// 동기 marker 번호의 특수 값이다(Docs/Design/AnimationRuntime 8.4절, UE MarkerIndexSpecialValues).
// Boundary는 클립 시작(앞)·끝(뒤) 경계, Uninitialized는 아직 찾지 않음이다.
inline constexpr int32 ClipMarkerBoundary = -1;
inline constexpr int32 ClipMarkerUninitialized = -2;

// 현재 위치 앞·뒤 동기 marker 하나다(UE FMarkerPair). markerIndex는 클립 syncMarkers 번호 또는 특수
// 값이고, timeToMarker는 그 marker까지의 시간(초 — 앞은 음수)이다.
struct ClipMarkerPair {
    int32 markerIndex = ClipMarkerUninitialized;
    float timeToMarker = 0.0f;
};

} // namespace rocks
