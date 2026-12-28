#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshSource/MeshSource.h>

// 정적 메시 임포트 서비스다(Docs/Design/MeshAnimationAssets 5.5.3절·10절 — MA2b3). 파일 형식을 읽는
// 임포터(교환 형식 UX3b, 뒤의 glTF·FBX)가 AssetImporter::Import 안에서 메모리 MeshSource와 값으로
// StaticMeshImportSpec을 만들어 부르면, 서비스가 Output()으로 받은 StaticMesh 객체를 채운다(원본
// bulk는 AddBulk, 참조는 OpenAsset). 텍스처 TextureImportSpec과 같은 역할이다.
namespace rocks {

// 대상 프로파일별 값 하나다(PerPlatformFloat·PerPlatformInt32의 perPlatform 항목 — profile은
// TargetProfile id).
struct StaticMeshImportFloat {
    StringView profile{};
    float value = 0.0f;
};

struct StaticMeshImportInt {
    StringView profile{};
    int32 value = 0;
};

// 원본 LOD 하나다. source·bakedSource는 null이면 없음이고 둘 중 하나는 있어야 한다. 포인터와
// span은 ImportStaticMesh가 끝날 때까지 산다.
struct StaticMeshImportLod {
    const MeshSource* source = nullptr;
    const MeshSource* bakedSource = nullptr;
    MeshBuildSettings build;
    MeshReductionSettings reduction;
    float screenSize = 0.0f;
    Span<const StaticMeshImportFloat> screenSizePerPlatform{};
};

// 머티리얼 슬롯 하나다(material·overlayMaterial은 null이면 비움 — 그 밖은 MaterialBase 파생 에셋).
struct StaticMeshImportSlot {
    StringView slotName{};
    StringView importedSlotName{};
    AssetId material{};
    AssetId overlayMaterial{};
    MeshUvDensity uvDensity;
    // 같은 임포트에서 만든 보조 머티리얼. material id와 함께 지정할 수 없다.
    ObjectHandle materialOutput{};
};

// 소켓 하나다(MeshSocket 필드 — createdAtImport 기본값은 참이다: 임포터가 만든 소켓이다. MeshSocket
// 기본값(거짓)은 편집기에서 만든 소켓의 값이다).
struct StaticMeshImportSocket {
    StringView name{};
    Vec3d relativeLocation{};
    Rotator<double> relativeRotation{};
    Vec3d relativeScale = Vec3d(1.0, 1.0, 1.0);
    StringView tag{};
    bool createdAtImport = true;
};

// 빌드할 때 메시를 미는 높이 그림이다(MeshDisplacementMap — Docs/Design/Polyte 9.8.1절). 배열의
// 번호가 슬롯 번호다.
struct StaticMeshImportDisplacementMap {
    // Texture2D다. null이면 그 슬롯은 밀지 않는다.
    AssetId texture{};
    float magnitude = 0.0f;
    float center = 0.0f;
};

// 정적 메시 임포트 명세다(5.5.3절 2). 기본값은 StaticMesh 기본값과 같다.
//
// 사용 예(임포터 Import 안):
//   MeshSource source(allocator);           // 파일 형식에서 채운다
//   StaticMeshImportLod lod;
//   lod.source = &source;
//   StaticMeshImportSpec spec;
//   spec.lods = Span<const StaticMeshImportLod>(&lod, 1);
//   auto output = context.Output({}, TypeIdOf<StaticMesh>());
//   if (!output) { return Result<void>::Failure(output.Error()); }
//   return ImportStaticMesh(context, output.Value(), spec);
struct StaticMeshImportSpec {
    Span<const StaticMeshImportLod> lods{};
    Span<const StaticMeshImportSlot> slots{};
    // (lod, section) 엄격 증가다.
    Span<const MeshSectionInfoEntry> sectionInfo{};
    Span<const StaticMeshImportSocket> sockets{};
    // 단순 충돌 값(null이면 없음)과 볼록 형상마다의 점·index다(convexes[i] = collision->convexes[i]
    // — 그 struct의 vertices·indices ref는 서비스가 채운다).
    const SimpleCollision* collision = nullptr;
    Span<const ConvexGeometry> convexes{};
    CollisionComplexity complexity = CollisionComplexity::Default;
    // 메시 기본 충돌 값이다(null이면 BodyCollisionDefaults 기본값 — PhysicsModule 7.1.28절). 충돌
    // 설정이라 재임포트는 옛 값을 보존한다(replaceSettingsOnReimport면 명세 값).
    const BodyCollisionDefaults* defaultCollision = nullptr;
    int32 lodForCollision = 0;
    bool doubleSidedGeometry = false;
    // 복합 충돌과 함께 UV를 저장할지다(StaticMesh::supportPhysicalMaterialMasks).
    bool supportPhysicalMaterialMasks = false;
    AssetId complexCollisionMesh{};
    AssetId distanceFieldReplacementMesh{};
    bool generateMeshDistanceField = false;
    float distanceFieldSelfShadowBias = 0.0f;
    // 쿠킹이 면적 가중 표본 표를 만든다(UE bSupportUniformlyDistributedSampling — Plume 9.20.8절).
    bool supportUniformlyDistributedSampling = false;
    int32 lightMapResolution = StaticMeshDefaultLightMapResolution;
    int32 lightMapCoordinateIndex = 0;
    Vec3d positiveBoundsExtension{};
    Vec3d negativeBoundsExtension{};
    bool autoComputeLodScreenSize = true;
    StringView lodGroup{};
    int32 minLod = 0;
    Span<const StaticMeshImportInt> minLodPerPlatform{};
    int32 numStreamedLods = StaticMeshGroupStreamedLods;
    Span<const StaticMeshImportInt> numStreamedLodsPerPlatform{};
    VirtualGeometrySettings virtualGeometry;
    Span<const StaticMeshImportDisplacementMap> displacementMaps{};
    // 재임포트에서도 설정(LOD 빌드·축소·화면 크기, 에셋 설정·참조)과 LOD 목록·슬롯 머티리얼·
    // 단순 충돌을 명세 값으로 바꾼다(교환 경로처럼 원본 쪽이 설정의 정본일 때). 거짓이면
    // 재임포트가 옛 값을 보존한다(UE와 같다).
    bool replaceSettingsOnReimport = false;
    // 끝에 라이트맵 설정 제약(EnforceStaticMeshLightmapRestrictionsFromSource — Docs/Design/Ignis
    // 14.7.3절)을 에셋 값에 적용하고 바뀐 필드마다 LightmapSettingAdjusted 경고를 남긴다. 교환
    // 경로는 UE가 이미 적용한 값을 그대로 받으므로 끈다.
    bool enforceLightmapRestrictions = true;
};

// spec으로 output(context.Output이 준 StaticMesh)을 채운다(5.5.3절). 먼저 모두 검증하고(LOD 수
// 1–StaticMeshMaxLods → LOD마다 원본이나 baked → 원본마다 ValidateMeshSource → 섹션 정보 순서·LOD
// 범위 → 슬롯 수 → 이름·프로파일 키 → 단순 충돌·볼록 형상 → 참조 타입) 그다음에 원본·볼록 형상
// bulk를 context.AddBulk로 넘기고 필드를 쓴다. 새 임포트는 임포트가 정하는 필드를 모두 쓴다.
// 재임포트(context.IsExistingOutput(output))는 사용자 편집을 보존한다(5.5.3절 6 —
// importedSlotName이 같은 옛 슬롯의 slotName·머티리얼·UV 밀도, 편집기에서 만든 소켓, LOD·에셋 설정,
// 명세에 충돌이 없을 때의 단순 충돌, 명세 LOD 뒤에 있던 따로 넣은 LOD·생성 LOD와 그것이 쓰는
// 슬롯·섹션 정보 — Docs/Design/MeshEditor 10장 MXD19). replaceSettingsOnReimport면 이것들도 명세
// 값이다. 따로 넣은 LOD가 명세 LOD와 번호가 겹치면 바꾸고 ImportedLodReplaced를 남긴다.
// renderData는 비운다. 값 정리는 하지 않는다(빌드 몫 — 3.3절).
//
// 오류(진단은 context.Fail): LOD 수·원본 없음·섹션 정보·슬롯 수·이름(intern의 원래 오류)·프로파일
// 키 (비었거나 겹침) InvalidSetting(detail = 위치), 원본 검증 실패는 ValidateMeshSource의
// 코드(detail = LOD — meshFailure가 null이 아니면 세부 진단도 채운다), 충돌·볼록 형상 수
// InvalidCollisionData(detail = 형상 번호), 참조 타입 TypeMismatch(detail = 슬롯 i의 material
// 2i·overlay 2i+1, 그 뒤 complexCollisionMesh·distanceFieldReplacementMesh·displacementMaps
// 차례), 유한하지 않은 displacementMaps 값 InvalidSetting(detail = 슬롯), 참조 열기 실패는
// OpenAsset의 오류(진단은 문맥 — 자기 자신은 InvalidArgument), output이 StaticMesh가 아님
// TypeMismatch, 할당 실패. 실패하면 output은 부분적으로 바뀔 수 있다(서비스가 출력을 버린다 —
// AssetImporter 계약).
ROCKS_MESHTOOLS_API Result<void> ImportStaticMesh(AssetImportContext& context, ObjectHandle output,
                                                  const StaticMeshImportSpec& spec,
                                                  MeshDiagnostic* meshFailure = nullptr) noexcept;

} // namespace rocks
