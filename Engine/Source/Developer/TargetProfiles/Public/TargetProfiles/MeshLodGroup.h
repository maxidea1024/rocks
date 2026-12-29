#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>

// 정적 메시의 LOD 그룹 값이다(Docs/Design/MeshAnimationAssets 5.8절, UE FStaticMeshLODGroup과
// BaseEngine.ini [StaticMeshLODSettings]). 메시는 그룹 이름만 저장하고 값은 대상 프로파일의 테이블
// meshLodGroups에 있다.
//
// 프로파일은 셰이더 도구도 읽으므로 이 모듈은 Mesh를 링크하지 않는다. 그래서 enum을 따로 둔다. 값
// 차례가 Mesh의 enum과 같은지는 MeshTools가 static_assert로 본다.
namespace rocks {

struct TargetProfile;

// 축소를 멈추는 기준이다(Mesh MeshReductionTermination과 값 차례가 같다).
ROCKS_ENUM()
enum class MeshLodGroupTermination : uint8 {
    Triangles,
    Vertices,
    // 둘 가운데 먼저 맞는 것이다.
    Any
};

// 메시 특징의 중요도다(Mesh MeshFeatureImportance와 값 차례가 같다).
ROCKS_ENUM()
enum class MeshLodGroupImportance : uint8 {
    Off,
    Lowest,
    Low,
    Normal,
    High,
    Highest
};

// 그룹 값의 범위다. 벗어나면 프로파일을 읽지 못한다(TargetProfileField::MeshLodGroup).
inline constexpr uint32 MeshLodGroupMaxLods = 8;
inline constexpr int32 MeshLodGroupMaxLightMapResolution = 4096;
inline constexpr uint32 MeshLodGroupMinTriangles = 2;
inline constexpr uint32 MeshLodGroupMinVertices = 4;
inline constexpr float MeshLodGroupMaxDeviation = 1000.0f;
inline constexpr float MeshLodGroupMinPixelError = 1.0f;
inline constexpr float MeshLodGroupMaxPixelError = 1000.0f;
inline constexpr float MeshLodGroupMaxWeldingThreshold = 10.0f;
inline constexpr float MeshLodGroupMaxHardAngle = 180.0f;
inline constexpr int32 MeshLodGroupMaxImportanceBias = 5;

// LOD 그룹 하나다. 두 종류의 값이 있다.
// - 기본값: 메시가 그룹을 고를 때 메시에 복사한다. 그 뒤에 고쳐도 메시는 그대로다.
// - 보정(이름이 Scale과 Bias로 끝나는 필드): 쿠킹할 때 메시의 축소 설정에 곱하거나 더한다.
// 플랫폼마다
//   다르게 둘 수 있다.
//
// 사용 예(프로젝트 `Config/TargetProfiles/Android.json5` — 키별로 병합한다):
//   {"meshLodGroups": {"SmallProp": {"lodPercentTrianglesScale": 0.5},
//                      "Crowd": {"lodCount": 3, "lodPercentTriangles": 0.25}}}
ROCKS_STRUCT()
struct MeshLodGroup {
    ROCKS_GENERATED_BODY()

    explicit MeshLodGroup(Allocator& allocator) noexcept
        : displayName(allocator), maxTriangles(allocator), maxVertices(allocator) {
    }

    // 편집기에 보일 이름이다. 비면 그룹 이름을 낱말로 나눠 쓴다.
    ROCKS_PROPERTY() String displayName;

    // ---- 기본값 ----
    // 만들 LOD 수다(1–MeshLodGroupMaxLods).
    ROCKS_PROPERTY() uint32 lodCount = 1;
    // 스트리밍할 LOD 수다. supportLodStreaming이 거짓이면 0으로 본다.
    ROCKS_PROPERTY() uint32 streamedLods = 0;
    ROCKS_PROPERTY() bool supportLodStreaming = false;
    // 라이트맵 해상도다(0–MeshLodGroupMaxLightMapResolution, 4의 배수로 올려 쓴다).
    ROCKS_PROPERTY() int32 lightMapResolution = 64;
    ROCKS_PROPERTY()
    MeshLodGroupTermination terminationCriterion = MeshLodGroupTermination::Triangles;
    // LOD 0의 비율(0–1)이다.
    ROCKS_PROPERTY() float basePercentTriangles = 1.0f;
    ROCKS_PROPERTY() float basePercentVertices = 1.0f;
    // LOD가 하나 늘 때마다 앞 LOD의 비율에 곱하는 값(0–1)이다.
    ROCKS_PROPERTY() float lodPercentTriangles = 1.0f;
    ROCKS_PROPERTY() float lodPercentVertices = 1.0f;
    // LOD마다의 최대 수다. 없는 칸은 제한이 없다. 뒤 LOD는 앞 LOD의 최대 수를 넘지 않는다.
    ROCKS_PROPERTY() Array<uint32> maxTriangles;
    ROCKS_PROPERTY() Array<uint32> maxVertices;
    ROCKS_PROPERTY() float maxDeviation = 0.0f;
    ROCKS_PROPERTY() float pixelError = 8.0f;
    ROCKS_PROPERTY() float weldingThreshold = 0.0f;
    ROCKS_PROPERTY() float hardAngleThreshold = 80.0f;
    ROCKS_PROPERTY()
    MeshLodGroupImportance silhouetteImportance = MeshLodGroupImportance::Normal;
    ROCKS_PROPERTY() MeshLodGroupImportance textureImportance = MeshLodGroupImportance::Normal;
    ROCKS_PROPERTY() MeshLodGroupImportance shadingImportance = MeshLodGroupImportance::Normal;

    // ---- 보정 ----
    // LOD 0의 비율에 곱하는 값(0–1)이다.
    ROCKS_PROPERTY() float basePercentTrianglesScale = 1.0f;
    ROCKS_PROPERTY() float basePercentVerticesScale = 1.0f;
    // 뒤 LOD의 비율에 곱하는 값(0–1)이다.
    ROCKS_PROPERTY() float lodPercentTrianglesScale = 1.0f;
    ROCKS_PROPERTY() float lodPercentVerticesScale = 1.0f;
    // 더하는 값이다.
    ROCKS_PROPERTY() float maxDeviationBias = 0.0f;
    ROCKS_PROPERTY() float pixelErrorBias = 0.0f;
    ROCKS_PROPERTY() float weldingThresholdBias = 0.0f;
    ROCKS_PROPERTY() float hardAngleThresholdBias = 0.0f;
    // 중요도의 단계에 더하는 값이다(−MeshLodGroupMaxImportanceBias–MeshLodGroupMaxImportanceBias).
    ROCKS_PROPERTY() int32 silhouetteImportanceBias = 0;
    ROCKS_PROPERTY() int32 textureImportanceBias = 0;
    ROCKS_PROPERTY() int32 shadingImportanceBias = 0;
};

// 그룹의 값이 모두 범위 안인지다(5.8.1절).
ROCKS_TARGETPROFILES_API bool IsMeshLodGroupValid(const MeshLodGroup& group) noexcept;

// 이름이 name인 그룹이다. 이름은 Name처럼 대소문자를 가리지 않고 견준다. 테이블에 없거나 None이면
// null이다. 돌려준 포인터는 profile을 고치거나 없앨 때까지 쓸 수 있다.
//
// 사용 예:
//   const MeshLodGroup* group = FindMeshLodGroup(profile, "SmallProp");
ROCKS_TARGETPROFILES_API const MeshLodGroup* FindMeshLodGroup(const TargetProfile& profile,
                                                              StringView name) noexcept;

} // namespace rocks
