// 월드 위치(m)를 구름과 함께 이동하는 좌표계로 바꾼다. 주 view와 그림자가 같은 시각을 쓴다.
float3 CloudCameraMeters() {
    const float3 camera = (cameraPositionHigh + cameraPositionLow) * 0.01;
    return float3(camera.xy - atmosphereCloudMotion.xy * time, camera.z);
}

// 태양과 평행한 직선이 구름층 밑면과 만나는 위치다. 산과 지붕의 높이 차이를 보존한다.
float2 CloudSunSlope() {
    return atmosphereLight0Direction.xy / max(atmosphereLight0Direction.z, 0.025);
}

// 맵의 중심은 CPU에서 이 간격의 정수 배 단위로만 옮긴다.
static const float CloudTexelMeters = 3.0;
