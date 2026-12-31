#pragma once

#include <Base/Types.h>

// 추출이 내는 진단의 detail 값이다(Docs/Design/Ignis 14.8.5·14.9.8·14.12·14.13절). 내는 쪽과 문구를
// 만드는 쪽(FormatBakeDiagnostic)이 함께 쓴다.
namespace rocks::bake_extract {

// 위 32 bit에 원인이나 두 번째 수를 두는 detail의 위치다.
inline constexpr uint32 DiagnosticCauseShift = 32;

// IGN002: 해상도 0, 좌표 번호의 채널 없음, 모든 삼각형의 UV 넓이가 0.
inline constexpr uint64 MissingResolution = 1;
inline constexpr uint64 MissingChannel = 2;
inline constexpr uint64 MissingArea = 3;

// IGN010: 인스턴스 메시, Terrain. 3은 쓰지 않는다(휘는 메시를 굽지 않던 때의 값).
inline constexpr uint64 InstancedTarget = 1;
inline constexpr uint64 TerrainTarget = 2;

// IGN023과 IGN030의 아래 32 bit: 하늘 cube, IES 텍스처, rect 광원의 소스 텍스처. IGN030은 위 32
// bit에 원인 AssetDiagnosticCode를 둔다.
inline constexpr uint64 SkyTextureDetail = 1;
inline constexpr uint64 IesTextureDetail = 2;
inline constexpr uint64 LightSourceTextureDetail = 3;

// IGN023: 머티리얼 텍스처. 광원의 소스 텍스처와 값이 같고 진단의 에셋이 둘을 가른다.
inline constexpr uint64 MaterialTextureDetail = 3;

// IGN031 bit: 좌표 번호, 해상도.
inline constexpr uint64 AdjustedCoordinateIndex = 1;
inline constexpr uint64 AdjustedResolution = 2;

// IGN032: 패키지를 열 수 없거나 StaticMesh가 아님, 원본 LOD 빌드 실패.
inline constexpr uint64 MeshOpenFailed = 1;
inline constexpr uint64 MeshBuildFailed = 2;

// IGN033. 번역 오류는 MaterialTranslationErrorBase에 MaterialDiagnosticCode를 더한 값이다.
inline constexpr uint64 FormatFactsMissing = 1;
inline constexpr uint64 MaterialDependencyMissing = 2;
inline constexpr uint64 MaterialContractViolation = 3;
inline constexpr uint64 MaterialUnavailable = 4;
inline constexpr uint64 MaterialTranslationErrorBase = 100;

// IGN034의 아래 32 bit다. 위 32 bit는 원인 AssetDiagnosticCode다(MaterialTextureFailureDetail).
inline constexpr uint64 MaterialTextureEmptySlot = 1;
inline constexpr uint64 MaterialTextureWrongClass = 2;
inline constexpr uint64 MaterialTextureCannotBuild = 3;
inline constexpr uint64 MaterialTextureNoData = 4;
// 실행 중에 그리는 텍스처라 구울 내용이 없다.
inline constexpr uint64 MaterialTextureRenderTarget = 5;

// IGN036: 굽기가 다루지 않는 종류의 컴포넌트, 하늘 전용 메시를 열거나 빌드할 수 없음.
inline constexpr uint64 SkyPrimitiveUnsupported = 1;
inline constexpr uint64 SkyMeshUnavailable = 2;

// IGN037.
inline constexpr uint64 AtmosphereMedium = 1;
inline constexpr uint64 FogMedium = 2;
inline constexpr uint64 CloudMedium = 3;

// IGN038: 구름 머티리얼의 도메인이 Volume이 아님, 불투명 장면이 구름에 만드는 그림자를 넣지 않음.
inline constexpr uint64 CloudDomainMismatch = 1;
inline constexpr uint64 CloudIgnoresOpaqueShadow = 2;

} // namespace rocks::bake_extract
