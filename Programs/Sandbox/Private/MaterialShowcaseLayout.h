#pragma once

#include "MaterialShowcaseTrack.h"

#include <Base/Types.h>

namespace sandbox {

// 머티리얼 쇼케이스 롤러코스터 배치 수치다(Docs/Design/MaterialSystem 20.24절). 궤도 점·역 자리·
// 전시물 옆 거리는 생성 헤더 MaterialShowcaseTrack.h(make_showcase.py)가 주고, 여기는 맵 코드
// (MaterialShowcase.cpp)와 시험(EngineHost.cpp)이 같이 쓰는 메시 크기·역 상자 크기다. 단위 cm.
namespace showcase_layout {

// SM_ShowcasePedestal 높이와 SM_ShowcaseSphere 반지름이다(make_showcase.py의 m 값 × 100).
constexpr double PedestalHeight = 30.0;
constexpr double SphereRadius = 50.0;

// 역 터널(20.14·20.24절 — SM_Cube 상자로 짓는다)이다: 안쪽 폭·높이·길이, 벽·천장 두께, 바닥 판
// 두께다. 축은 궤도 아래 직선(+X)이고 양쪽 끝이 트여 있다.
constexpr double TunnelWidth = 500.0;
constexpr double TunnelHeight = 400.0;
constexpr double TunnelLength = 2400.0;
constexpr double TunnelWallThickness = 40.0;
constexpr double TunnelFloorThickness = 2.0;
static_assert(showcase_track::TunnelExitX - showcase_track::TunnelInnerEndX == TunnelLength,
              "the generated track and the station tunnel need the same length "
              "(make_showcase.py TUNNEL_LENGTH)");

// 승강장(20.24절): 터널 오른쪽(+Y) 벽을 따라 놓는 폭과 윗면 높이다.
constexpr double StationPlatformWidth = 120.0;
constexpr double StationPlatformHeight = 80.0;

} // namespace showcase_layout

} // namespace sandbox
