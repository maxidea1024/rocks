#pragma once

namespace rocks {

// 초점 거리 보간 상태다(UE UCineCameraComponent의 CurrentFocusDistance·LastFocusDistance·
// bResetInterpolation — 37.11.3절). 처음은 재설정이라 첫 view는 보간 없이 맞춘다(UE는 로드 때만 —
// 37.7절 27항). camera cut이면 resetInterpolation을 세우고, Component의 view 계산 끝에 내린다.
struct CinematicFocusState {
    // 이번 view의 초점 거리다(cm).
    double currentFocusDistance = 0.0;
    double lastFocusDistance = 0.0;
    bool resetInterpolation = true;
};

} // namespace rocks
