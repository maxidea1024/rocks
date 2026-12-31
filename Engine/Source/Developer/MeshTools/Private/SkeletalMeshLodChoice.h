#pragma once

#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MeshSource/MeshSourceData.h>

// 스킨 메시 원본 LOD 하나를 무엇으로 만들지 고른다(Docs/Design/MeshAnimationAssets 6.8.3절,
// Docs/Design/MeshEditor 5.2절). 쿠킹(SkeletalMeshCook.cpp), 천 편집(ClothingEditing.cpp),
// 섹션·morph 목록이 같이 쓴다. 모듈 안 헤더다.
namespace rocks {

struct SkeletalMeshSourceLod;

// 원본 LOD 하나를 만드는 방법이다.
struct SkeletalLodBuildChoice {
    // 만들 수 있는지다. 거짓이면 쿠킹은 이 LOD를 뺀다.
    bool hasInput = false;
    // 조립 메시인데 바탕에 원본이 없어, 빈 바탕을 만들거나 그것을 줄이는
    // LOD인지다(Docs/Design/Polyte 11.6.2절). 이때 hasInput은 거짓이고 data는 null이다. 쿠킹만 이런
    // LOD를 만든다.
    bool emptyBase = false;
    // 자료를 가진 원본 LOD다. 앞 LOD를 줄이는 LOD면 그 기준의 것이다. 못 만들면 MeshNoIndex다.
    uint32 dataLod = MeshNoIndex;
    // 섹션 정보 표에서 읽을 LOD다. 앞 LOD를 줄이는 LOD이고 자기 섹션이 표에 모두 있지 않으면 기준의
    // 것이다.
    uint32 sectionLod = 0;
    // dataLod의 bakedSource를 쓰는지다.
    bool baked = false;
    // 줄이는지다.
    bool reduces = false;
    // 줄일 앞 LOD의 번호다(그 LOD의 마지막 결과를 줄인다). MeshNoIndex면 data를 빌드한다.
    uint32 reduceFrom = MeshNoIndex;
    // 축소 설정의 기준 LOD를 쓸 수 없어 LOD 0으로 바꿨는지다(쿠킹 UnsupportedSetting 경고).
    bool replacedBase = false;
    // 만든 LOD에 morph target이 있는지다(줄이는 단계마다 remapMorphTargets가 참이어야 남는다).
    bool keepsMorphTargets = true;
    // 고른 원본(source 또는 bakedSource)이다. hasInput이 거짓이면 null이다. mesh가 살아 있고 그
    // LOD가 바뀌지 않는 동안 유효하다.
    const MeshSourceData* data = nullptr;
    // 유효 빌드 설정이다(baked면 buildScale 1·법선·tangent 다시 계산 안 함 — 교환 경로의 baked는
    // 법선·tangent가 이미 들어 있다, MeshAnimationAssets 5.5.2절 5). 앞 LOD를 줄이면 가중치
    // 정밀도는 기준의 것이다.
    SkinnedMeshBuildSettings settings;

    // 쿠킹이 이 LOD를 만드는지다.
    bool IsCooked() const noexcept {
        return hasInput || emptyBase;
    }

    // 고른 원본의 섹션 수다.
    uint32 SectionCount() const noexcept {
        return data != nullptr ? data->polygonGroupCount : 0;
    }
};

// mesh의 lod번 원본 LOD를 만드는 방법을 고른다. 규칙(쿠킹과 같다): 생성
// LOD(IsSkeletalMeshLodGenerated)에 baked가 있으면 baked를 빌드한다. 생성 LOD에 baked가 없으면 축소
// 설정의 기준 LOD를 줄인다. 그 밖은 원본을 빌드한다. 원본이 없는 LOD 0과, 기준을 만들 수 없는 LOD는
// 입력이 없다(조립 메시면 emptyBase가 참이다). 할당하지 않는다.
//
// 사용 예:
//   const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, lod);
//   if (!choice.hasInput) { ... }   // 만들 수 없음
//   source.Load(*choice.data, package, names, &failure);
//
// 계약: lod < mesh.sourceLods.Size().
SkeletalLodBuildChoice ChooseSkeletalLodBuild(const SkeletalMesh& mesh, uint32 lod) noexcept;

// 생성 LOD lod가 축소 설정대로 줄일 LOD다(UE ReduceSkeletalMesh의 BaseLOD). 못 쓰는 값이면 LOD
// 0이고 replaced가 참이다. 자기 번호는 제 원본을 줄이는 것이다. baked 원본이 있는지는 보지 않는다.
uint32 SkeletalReductionBase(const SkeletalMeshSourceLod& source, uint32 lod,
                             bool& replaced) noexcept;

} // namespace rocks
