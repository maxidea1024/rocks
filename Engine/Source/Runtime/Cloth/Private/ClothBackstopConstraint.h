#pragma once

#include <Core/Containers/Array.h>

// 천 LOD 하나의 backstop 구속이다(Docs/Design/ClothSimulation 9.6.6절 — UE
// FPBDSphericalBackstopConstraint). skin 법선 반대쪽 구 안으로 들어간 동적 입자를 구 표면으로 민다.
namespace rocks {

struct ClothBackstopConstraint {
    // LOD 정점 수와 길이가 같은 BackstopRadius·BackstopDistance map이 둘 다 있어 켜졌는가다.
    bool enabled = false;
    // 천 데이터의 map 값(cm, LOD 안 번호)이다. 켜지지 않았으면 nullptr이다.
    const Array<float>* radii = nullptr;
    const Array<float>* distances = nullptr;
    // 천 설정 useLegacyBackstop이다(거리에 반지름이 이미 들어 있다 — AddCloth 때 읽는다).
    bool legacy = false;
};

} // namespace rocks
