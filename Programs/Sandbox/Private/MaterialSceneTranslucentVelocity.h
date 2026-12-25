#pragma once

#include "MaterialSceneVelocity.h"

// 장면 TV(반투명 velocity와 temporal 반응성 — Docs/Design/Renderer 54.6절 TS5a)다. 원점 카메라가
// +X의 cube 넷(한 변 100 cm)을 두 프레임 보고 깊이와 velocity를 CPU 식과 대조한다. 배경은
// 비어 있다.
namespace sandbox {

// 왼쪽(−Y)부터 cube 순서다. 호출자가 이 순서로 머티리얼을 준다.
enum class TranslucentVelocityObject : rocks::uint8 {
    // velocity를 켠 반투명이고 불투명도가 텍스처 좌표 U다. 둘째 프레임에 +Y로 움직인다.
    Moving,
    // 깊이만 쓰는 반투명이고 둘째 프레임에 +Y로 움직인다.
    FromDepth,
    // velocity를 켜지 않은 반투명이고 둘째 프레임에 +Y로 움직인다.
    Off,
    // 서 있는 불투명이고 temporal 반응성이 텍스처 좌표 U다.
    Responsive,
    Count
};

VelocitySceneCase TranslucentVelocitySceneCase() noexcept;

} // namespace sandbox
