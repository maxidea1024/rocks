// 형상 질의가 함께 쓰는 Jolt 설정이다(Docs/Design/PhysicsModule 4.5.2절). 장면 질의와 컴포넌트 대상
// 질의가 같은 접촉을 같은 값으로 돌려준다.
#pragma once

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/ActiveEdgeMode.h>
#include <Jolt/Physics/Collision/BackFaceMode.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
// clang-format on

namespace rocks::physics {

// 제자리 겹침 질의다. 닿기만 한 형상(깊이 0)도 겹침이고 삼각형 뒷면도 본다(UE — 7.1.29절).
inline JPH::CollideShapeSettings MakeCollideQuerySettings() noexcept {
    JPH::CollideShapeSettings settings;
    settings.mMaxSeparationDistance = 0.0f;
    settings.mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces;
    // Jolt 기본은 완만한 모서리의 접촉 법선을 삼각형 법선으로 바꾼다. 깊이는 그대로라 둘이
    // 어긋난다.
    settings.mActiveEdgeMode = JPH::EActiveEdgeMode::CollideWithAll;
    return settings;
}

// 길이 있는 sweep이다. 시작 겹침의 MTD(가장 깊은 점·깊이)를 받고(UE bComputeMTD), 멀어지는 방향의
// 시작 겹침도 찾는다(UE는 방향과 상관없이 시작 겹침을 낸다 — Jolt 기본 IgnoreBackFaces는 버린다).
// 삼각형 뒷면은 모으고 수집기가 단면 메시만 거른다(7.1.29절 PH6d2).
inline JPH::ShapeCastSettings MakeCastQuerySettings() noexcept {
    JPH::ShapeCastSettings settings;
    settings.mReturnDeepestPoint = true;
    settings.mBackFaceModeConvex = JPH::EBackFaceMode::CollideWithBackFaces;
    settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
    // Jolt 기본은 완만한 모서리에서 접촉 법선을 삼각형 법선으로 바꾸고, sweep 방향으로 뒷면인
    // 삼각형이면 뒤집는다. 그러면 바닥에 살짝 파묻혀 위로 떠나는 sweep의 법선이 땅속을 본다.
    settings.mActiveEdgeMode = JPH::EActiveEdgeMode::CollideWithAll;
    return settings;
}

} // namespace rocks::physics
