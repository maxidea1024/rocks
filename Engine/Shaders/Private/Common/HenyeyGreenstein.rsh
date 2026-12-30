// Henyey-Greenstein 위상 함수다(UE HenyeyGreensteinPhase — ParticipatingMediaCommon.ush, pbrt 규약:
// cosθ는 나가는 방향과 들어오는 빛 방향 사이). 볼륨 안개(Fog/VolumetricFog.rsf)와 지역 안개 볼륨
// (Fog/LocalFogVolumeCommon.rsh)이 같이 쓴다.
#ifndef ROCKS_HENYEY_GREENSTEIN_RSH
#define ROCKS_HENYEY_GREENSTEIN_RSH

static const float HenyeyGreensteinInvFourPi = 1.0 / (4.0 * 3.14159265358979);

// (1 − g²)/(4π(1 + g² + 2g·cosθ)^1.5)다(분모는 0 아래로 내려가지 않게 자른다).
float HenyeyGreensteinPhase(float g, float cosTheta) {
    const float numerator = 1.0 - g * g;
    const float denominator = 1.0 + g * g + 2.0 * g * cosTheta;
    return numerator * HenyeyGreensteinInvFourPi / pow(max(denominator, 1.0e-6), 1.5);
}

#endif
