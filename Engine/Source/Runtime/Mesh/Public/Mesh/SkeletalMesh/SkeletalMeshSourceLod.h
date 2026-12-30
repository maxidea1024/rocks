#pragma once

#include <Animation/AnimationClip.h>
#include <AssetRuntime/PerPlatformFloat.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Mesh/Common/MeshLodImportFile.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMeshClothBinding.h>
#include <Mesh/SkeletalMesh/SkeletalMeshMorphFile.h>
#include <Mesh/SkeletalMesh/SkeletalMeshReductionSettings.h>
#include <MeshSource/MeshSourceData.h>
#include <Object/SoftObjectRef.h>

// 스킨 메시 원본 LOD 하나다(Docs/Design/MeshAnimationAssets 6.3절·6.7.1절 4, UE
// FSkeletalMeshLODInfo + FSkeletalMeshSourceModel — SkinnedAssetCommon.h). 에디터 데이터라
// SkeletalMesh가 EditorOnly 배열로 갖는다.
namespace rocks {

// lodMaterialMap 원소의 "덮어쓰지 않음" 표지다(UE LODMaterialMap의 INDEX_NONE).
inline constexpr int32 SkeletalMeshNoMaterialRemap = -1;

// 원본 메시·스킨 빌드 설정·축소 설정·화면 크기·LOD 전환 여유·섹션 머티리얼 덮어쓰기·본 제거
// 설정이다. hasSource·hasBakedSource는 정적 메시와 같다(5.5.1절 6). 축소와 본 제거는 6.8절이다.
//
// 사용 예:
//   SkeletalMeshSourceLod lod(allocator);
//   lod.hasSource = true;
//   auto stored = mesh.Store(bulk, names, lod.source);   // MeshSource → 영속 형태
//   lod.screenSize.defaultValue = 0.3f;
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct SkeletalMeshSourceLod {
    ROCKS_GENERATED_BODY()

    // UE FSkeletalMeshLODInfo 기본값(SkinnedAssetCommon.h — ScreenSize{1.0}, WeightOfPrioritization
    // 1)이다.
    static constexpr float DefaultScreenSize = 1.0f;
    static constexpr float DefaultWeightOfPrioritization = 1.0f;

    explicit SkeletalMeshSourceLod(Allocator& allocator) noexcept
        : source(allocator), bakedSource(allocator), importFile(allocator), morphFiles(allocator),
          screenSize(allocator), lodMaterialMap(allocator), clothBindings(allocator),
          bonesToRemove(allocator), bonesToPrioritize(allocator), sectionsToPrioritize(allocator),
          bakePose(allocator), bakePoseOverride(allocator) {
        screenSize.defaultValue = DefaultScreenSize;
    }

    ROCKS_PROPERTY() bool hasSource = false;
    ROCKS_PROPERTY() MeshSourceData source;
    ROCKS_PROPERTY() bool hasBakedSource = false;
    ROCKS_PROPERTY() MeshSourceData bakedSource;
    // 기본 메시와 같은 파일에서 함께 임포트했는지다(UE bImportWithBaseMesh). 재임포트는 거짓인
    // LOD(따로 넣은 LOD·생성 LOD)를 남긴다(Docs/Design/MeshEditor 10장 MXD19).
    // 쿠킹 키에 넣지 않는다.
    ROCKS_PROPERTY() bool importedWithBase = false;
    // 이 LOD만 따로 임포트한 원본 파일이다(UE SourceImportFilename). 쿠킹 키에 넣지 않는다.
    ROCKS_PROPERTY() MeshLodImportFile importFile;
    // 이 LOD에 따로 넣은 morph target들이다(Docs/Design/MeshEditor 17.10절 MX9f3). 재임포트는 이
    // morph들을 새 원본으로 옮긴다. 쿠킹 키에 넣지 않는다.
    ROCKS_PROPERTY() Array<SkeletalMeshMorphFile> morphFiles;
    ROCKS_PROPERTY(Edit, Category = "Build Settings") SkinnedMeshBuildSettings build;
    ROCKS_PROPERTY(Edit, Category = "Reduction Settings") SkeletalMeshReductionSettings reduction;
    // LOD 화면 크기다(UE ScreenSize — 스킨 메시는 자동 계산이 없다).
    ROCKS_PROPERTY(Edit, Category = "LOD Info") PerPlatformFloat screenSize;
    // LOD를 바꿀 때의 화면 크기 여유다(UE LODHysteresis).
    ROCKS_PROPERTY(Edit, Category = "LOD Info", DisplayName = "LOD Hysteresis")
    float lodHysteresis = 0.0f;
    // 섹션 번호 → 머티리얼 슬롯 덮어쓰기다(SkeletalMeshNoMaterialRemap = 그대로 — UE
    // LODMaterialMap). 쿠킹이 섹션 materialIndex에 굽는다(6.7.1절 6).
    ROCKS_PROPERTY() Array<int32> lodMaterialMap;
    // 섹션별 천 바인딩이다(section 엄격 증가, 천 하나는 LOD마다 한 번 — Docs/Design/ClothSimulation
    // 7.7절, UE FSkelMeshSourceSectionUserData::ClothingData). 쿠킹이 clothSections로 굽는다.
    ROCKS_PROPERTY() Array<SkeletalMeshClothBinding> clothBindings;
    // 이 LOD에서 뺄 본(자식도 빠진다 — 6.8.2절)과, 줄일 때 늦게 없앨 본·섹션과 그 가중치(cm —
    // 6.8.1절 5)다(UE BonesToRemove·BonesToPrioritize·SectionsToPrioritize·WeightOfPrioritization).
    // 메시에 없는 이름과 번호는 건너뛴다.
    ROCKS_PROPERTY(Edit, Category = "LOD Info") Array<Name> bonesToRemove;
    ROCKS_PROPERTY(Edit, Category = "LOD Info") Array<Name> bonesToPrioritize;
    ROCKS_PROPERTY(Edit, Category = "LOD Info") Array<int32> sectionsToPrioritize;
    ROCKS_PROPERTY(Edit, Category = "LOD Info", Min = 0)
    float weightOfPrioritization = DefaultWeightOfPrioritization;
    // 뺀 본이 취할 pose다: 클립의 첫 프레임을 정점에 굽는다(6.8.7절, UE BakePose·BakePoseOverride).
    // 메시와 같은 스켈레톤의 클립이어야 하고, bakePoseOverride를 먼저 쓴다. 둘 다 비면 기준
    // pose다. 메시를 읽을 때 클립은 읽지 않는다.
    ROCKS_PROPERTY(Edit, Category = "LOD Info") SoftObjectRef<AnimationClip> bakePose;
    ROCKS_PROPERTY(Edit, Category = "LOD Info",
                   Help = "Clip that is used instead of Bake Pose. Its first frame is baked into "
                          "the vertices of the removed bones.")
    SoftObjectRef<AnimationClip> bakePoseOverride;
    // 이 LOD 전체 삼각형의 면적 가중 표를 쿠킹한다(UE FSkeletalMeshLODInfo::
    // bSupportUniformlyDistributedSampling — Docs/Design/Plume/09-DataPorts/
    // 09.21.7-Pu8g4Foundation.ko.md). 런타임은 쿠킹 LOD 표가 비었는지로 본다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "LOD Info",
                   Help = "Mesh supports uniformly distributed sampling in constant time. Memory "
                          "cost is 8 bytes per triangle. Example usage is uniform spawning of "
                          "particles.")
    bool supportUniformlyDistributedSampling = false;
};

// lodIndex번 원본 LOD가 생성 LOD인지다(UE USkeletalMesh::IsReductionActive — SkeletalMesh.cpp:623):
// 원본이 없거나 축소 설정이 원본을 줄인다. inline 축소(reduction.baseLod == lodIndex)면 원본의
// 정점·삼각형 수로, 아니면 수를 모르는 것(uint32 최댓값 — 비율 기준은 비율만, 절대 기준은 늘
// 참)으로 판정한다. inline 축소라도 baked가 있으면 수를 견주지 않는다: 만든 쪽(UE)은 쪼개진 렌더
// 정점으로 세어 이미 줄였으므로, 원본 수로 다시 세면 다른 기록을 빌드하게 된다.
ROCKS_MESH_API bool IsSkeletalMeshLodGenerated(const SkeletalMeshSourceLod& lod,
                                               int32 lodIndex) noexcept;

} // namespace rocks
