#pragma once

#include "MaterialSceneShadingModels.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/VoxelConeTracing.h>

// 장면 TX(지형 voxel — Docs/Design/Renderer 45.2.12절 TNR1d3)다. 지형 2×2 component를
// VoxelConeTracing(모드 1, 단계 셋, voxel 태양 그림자 맵)으로 그리고 프레임마다 voxel 자원을
// 읽는다. voxel 한 변이 50·100·200 cm라 단계마다 지형 LOD 0·1·2로 voxel화한다.
//
// run은 둘이다. TerrainOnly는 메시가 하나도 없는 장면을 한 프레임 그린다. FloorShadow는 지형 아래에
// 바닥 메시를 두고 프레임 셋을 그린다: (0) heightmap은 예약만 했다(Pending), (1) heightmap을
// 이음(장면 변경 없음), (2) 지형의 그림자를 끔.
namespace sandbox {

enum class TerrainVoxelSceneMode : rocks::uint8 {
    TerrainOnly,
    FloorShadow
};

inline constexpr rocks::uint32 TerrainVoxelSceneFloorFrames = 3;
// FloorShadow에서 heightmap을 잇는 프레임과 지형 그림자를 끄는 프레임이다.
inline constexpr rocks::uint32 TerrainVoxelSceneBindFrame = 1;
inline constexpr rocks::uint32 TerrainVoxelSceneShadowOffFrame = 2;

// 바닥 plane(반 변 50 cm)의 가운데와 배율이다. 높이는 단계 0 voxel의 가운데라 한 층만 채운다.
inline const rocks::Vec3d TerrainVoxelSceneFloor(900.0, 0.0, -875.0);
inline constexpr double TerrainVoxelSceneFloorScale = 20.0;
// 빛 쪽 방향(정규화 전)과 세기다. 거의 바로 위라 지형 가운데 아래의 바닥이 모두 그늘이다.
inline const rocks::Vec3d TerrainVoxelSceneSunToward(-0.2, 0.1, 1.0);
inline constexpr double TerrainVoxelSceneSunLevel = 3.0;

rocks::render::VoxelConeTracingSettings TerrainVoxelSceneSettings() noexcept;

struct TerrainVoxelSceneReadback {
    explicit TerrainVoxelSceneReadback(rocks::Allocator& allocator) noexcept : frames(allocator) {
    }

    bool present = false;
    // 프레임마다의 voxel 자원(opacity·재질·radiance atlas, 페이지 테이블, 창 원점)이다.
    rocks::Array<VoxelSceneViewReadback> frames;
};

using TerrainVoxelSceneCheck = void (*)(bool, const char*) noexcept;

// (a) TerrainOnly: 창 안 모든 페이지의 opacity가 CPU 참조(지형 조각 × 삼각형 분리축 판정)와 같다.
// brick이 없는 페이지의 참조는 비어 있다. 세 단계 모두 지형 voxel이 있다. (b) 채워진 voxel의
// albedo는 지형 머티리얼 기본색(래스터가 덮지 못한 voxel은 회색 대체)이고 법선은 위를 본다. (c)
// FloorShadow: Pending 프레임은 지형 voxel이 없고 바닥이 밝다. 이은 프레임은 지형 voxel이 생기고 그
// 아래 바닥이 어둡다. 그림자를 끈 프레임은 지형 voxel이 그대로이고 바닥이 첫 프레임 밝기로
// 돌아온다.
void CheckTerrainVoxelScene(const char* label, const TerrainVoxelSceneReadback& terrainOnly,
                            const TerrainVoxelSceneReadback& floorShadow,
                            TerrainVoxelSceneCheck check) noexcept;

} // namespace sandbox
