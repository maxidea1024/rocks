// GPU Scene 항목의 경계 크기 w(GpuSceneBoundsExtentFloat4)를 푼다(Docs/Design/Renderer 55.4·56.3절). 양수면 인스턴스
// 묶음 번호 + 1, 음수면 −(스플라인 메시 값의 첫 원소 + 1), 0이면 둘 다 아니다. 값을 바로 uint로 바꾸면 음수가
// 정해지지 않은 번호가 된다.
#pragma once

// 인스턴스 묶음 번호 + 1이다. 묶음이 아니면 0이다.
uint GpuSceneGroupLink(float boundsExtentW) {
    return (uint)max(boundsExtentW, 0.0);
}

// 스플라인 메시 값의 첫 원소 + 1이다(InstanceCustomData). 스플라인 메시가 아니면 0이다.
uint GpuSceneSplineLink(float boundsExtentW) {
    return (uint)max(-boundsExtentW, 0.0);
}
