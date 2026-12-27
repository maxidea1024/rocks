#pragma once

#include "MeshBuildInternal.h"

namespace rocks {
class WorkerScheduler;
} // namespace rocks

// 정적 메시 빌드의 라이트맵 UV 단계다(Docs/Design/Ignis 14.7.2절, UE
// FMeshDescriptionHelper::GetRenderMeshDescription의 bGenerateLightmapUVs 갈래 —
// MeshDescriptionHelper.cpp:101–130). 코너 법선·tangent와 겹치는 wedge 테이블 뒤, 렌더 정점 앞에
// 부른다.
namespace rocks::mesh_build {

// 라이트맵 UV 설정 범위다(14.7.2절 설정 검증 — 3 미만은 여백을 뺀 해상도가 0 이하, 2048 초과는
// 래스터 고정 소수 상한 밖).
inline constexpr int32 MinLightmapResolutionLowest = 3;
inline constexpr int32 MinLightmapResolutionHighest = 2048;

// 라이트맵 UV 단계의 결과다. generated.corners는 corners를 가리킨다(이 객체가 렌더 정점 단계까지
// 살아 있어야 한다).
struct LightmapUvBuild {
    explicit LightmapUvBuild(Allocator& allocator) noexcept : corners(allocator) {
    }

    Array<Vec2> corners;
    GeneratedTexCoords generated;
};

// 라이트맵 UV 단계의 입력이다.
struct LightmapUvBuildInput {
    const MeshBuildSettings* settings = nullptr;
    // 값 정리한 작업 메시와 그 속성 대응이다.
    const MeshSource* work = nullptr;
    const WorkAttributes* attributes = nullptr;
    // 코너 법선(5단계 결과)이다.
    const CornerBasis* basis = nullptr;
    // 4단계 결과다.
    const OverlappingWedges* overlaps = nullptr;
    WorkerScheduler* scheduler = nullptr;
    Allocator* scratch = nullptr;
};

// generateLightmapUVs 설정 값을 검사한다(꺼져 있으면 보지 않는다 — UE와 같이 값을 쓰지 않는다).
// 범위 밖이면 false이고 field에 첫 필드가 든다.
bool ValidateLightmapSettings(const MeshBuildSettings& settings,
                              MeshBuildSettingField& field) noexcept;

// 라이트맵 UV를 만든 LOD의 UV 채널 수다(채널 규칙 — 목적지가 원본 채널 수 밖이면 늘린다).
// generateLightmapUVs가 켜져 있을 때 쓴다.
uint32 LightmapUvChannelCount(const MeshBuildSettings& settings, uint32 sourceChannels) noexcept;

// 라이트맵 UV를 만든다(14.7.2절). 채널 규칙(src·dst 자름, 채널 늘림)을 적용해
// result.texCoordChannels를 갱신하고, 배치에 성공하면 out.generated가 결과 채널의 코너 값을
// 가리킨다. 배치 실패는 result.warnings에 LightmapUvPackFailed를 붙이고 결과 채널을 쓰지 않는다
// (새로 늘린 채널이면 0, 원래 채널이면 원본 값). 생성이 꺼져 있거나 코너가 없으면 아무것도 하지
// 않는다. 결정적 부동소수점 환경 안에서 부른다. 오류: 할당 실패.
Result<void> BuildLightmapUvs(const LightmapUvBuildInput& input, StaticMeshBuildResult& result,
                              LightmapUvBuild& out) noexcept;

} // namespace rocks::mesh_build
