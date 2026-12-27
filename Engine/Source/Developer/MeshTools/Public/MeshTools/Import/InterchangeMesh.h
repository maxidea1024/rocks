#pragma once

#include <MeshTools/StaticMeshImport.h>
#include <AnimationTools/SkeletonImport.h>
#include <Core/Containers/HashMap.h>
#include <Core/Time/FrameRate.h>

namespace rocks::mesh_import {

// 본 번호순 트랙이다. 등간격 표본의 수는 frameCount + 1이다.
struct InterchangeTrack {
    explicit InterchangeTrack(Allocator& allocator) noexcept
        : translation(allocator), rotation(allocator), scale(allocator) {
    }
    Array<Vec3> translation;
    Array<Quat> rotation;
    Array<Vec3> scale;
};

struct InterchangeClip {
    explicit InterchangeClip(Allocator& allocator) noexcept : tracks(allocator) {
    }
    FrameRate rate = FrameRate::TryCreate(30, 1).Value();
    uint32 frames = 0;
    Array<InterchangeTrack> tracks;
};

// 임포트 한 번의 정점·코너와 중복 제거한 변을 소유한다. allocator는 메시보다 오래 살아야 한다.
struct ROCKS_MESHTOOLS_API InterchangeMesh {
    explicit InterchangeMesh(Allocator& allocator) noexcept
        : slotNames(allocator), slots(allocator), boneNames(allocator), bones(allocator),
          clips(allocator), source(allocator), edges(allocator) {
    }

    // 파서가 해제된 뒤에도 슬롯 이름과 보조 출력을 유지한다. context는 임포트 호출 중에만 유효하다.
    AssetImportContext* context = nullptr;
    Array<String> slotNames;
    Array<StaticMeshImportSlot> slots;
    Result<uint32> AddSlot(StringView name, ObjectHandle material = {}) noexcept;

    // 스킨 경로에서는 본 이름과 기준 자세를 원본 문서 해제 뒤까지 소유한다.
    Array<String> boneNames;
    Array<SkeletonImportBone> bones;
    Array<InterchangeClip> clips;
    bool skinned = false;
    Result<void> AddBone(StringView name, int32 parent, const Mat4d& local) noexcept;
    Result<void> SetWeights(uint32 vertex, Span<const uint32> joints,
                            Span<const float> weights) noexcept;

    bool discardedAttributes = false;
    bool missingTangents = false;
    // 파일에 법선이 없는 부분이 있어 리더가 평면 법선을 만들었다.
    bool generatedNormals = false;
    MeshSource source;
    HashMap<uint64, uint32> edges;
    Result<void> Triangle(uint32 a, uint32 b, uint32 c, uint32 group = 0) noexcept;
};

// 원본의 행벡터 좌표를 엔진 축과 cm 단위로 옮기는 기저 행렬이다(UE와 같은 축 — Y 위는
// (x, z, y), Z 위는 (x, -y, z)). 행렬식이 음수라 오른손 원본의 index 순서는 그대로 둔다.
// 근거: Docs/Design/MeshInterchangeAppearance.ko.md의 좌표와 정점 속성 규칙.
ROCKS_MESHTOOLS_API Mat4d InterchangeBasis(bool zUp, double centimeters) noexcept;

// 바인드 변환의 아핀 마지막 열을 보존한다. 투영·특이 행렬은 실패한다.
ROCKS_MESHTOOLS_API Result<Mat4d> TryInverseBindTransform(const Mat4d& matrix) noexcept;

// 새 임포트의 라이트맵 UV 결과 채널(dstLightmapIndex, LOD 0이면 lightMapCoordinateIndex도)이다:
// 첫 빈 채널 = 원본 코너 TexCoord 채널 수(속성이 없으면 1로 본다), 그것이 MeshMaxTexCoords
// 이상이면 1(Docs/Design/Ignis 14.7.3절, UE InterchangeStaticMeshFactory.cpp:1022–1033).
ROCKS_MESHTOOLS_API int32 InterchangeLightmapChannel(const MeshSource& source) noexcept;

using MeshReader = Result<void> (*)(Span<const AssetImportSource>, InterchangeMesh&) noexcept;

// 소유 스레드에서 원본을 읽은 뒤 주 출력에 LOD 0을 저장한다. 실패 처리는 에셋 서비스가 맡는다.
ROCKS_MESHTOOLS_API Result<void> ImportInterchange(AssetImportContext& context, TypeId type,
                                                   MeshReader read) noexcept;

} // namespace rocks::mesh_import
