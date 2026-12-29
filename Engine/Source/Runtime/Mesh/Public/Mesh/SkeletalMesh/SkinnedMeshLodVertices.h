#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/SkinInfluence.h>
#include <Mesh/SkeletalMesh/SkinnedRenderLod.h>

namespace rocks {

class Package;
class SkeletalMesh;
struct ClothingData;
struct SkeletalMeshRenderData;

// 스킨 메시 렌더 LOD 하나의 정점·영향·index를 읽는 창이다. 압축한 값(접선·UV·가중치)을 풀어 준다.
// 위치·기저는 bind pose(메시 공간 cm)다 — 애니메이션한 값은 CPU skinning(AnimationRuntime
// SkinVertexPositionCpu)으로 구한다(Docs/Design/Plume/09-DataPorts/09.21.7-Pu8g4Foundation.ko.md).
//
// 사용 예(LOD 0 정점마다 bind 위치와 첫 영향 뼈):
//   auto lod = SkinnedMeshLodVertices::Open(mesh, package, 0);
//   if (!lod) { return Result<void>::Failure(lod.Error()); }
//   for (uint32 vertex = 0; vertex < lod.Value().VertexCount(); ++vertex) {
//       const SkinInfluence first = lod.Value().Influence(vertex, 0);
//       Scatter(lod.Value().Position(vertex), lod.Value().BoneMap()[first.boneMapIndex]);
//   }
//
// 번호를 받는 함수는 범위를 다시 검사하지 않는다. Index가 주는 정점 번호는 늘 범위 안이다. 무게가
// 0보다 큰 영향 칸의 boneMapIndex는 늘 BoneMap() 안이다(무게 0 칸은 bone map이 비었으면 0일 수
// 있다 — 쓰는 쪽은 무게 0 칸을 건너뛴다).
//
// 천 매핑·morph target·가중치 프로필은 읽지 않는다(쿠킹한 기본 가중치·bind 값만).
//
// 수명: 메시와 byte를 빌린다. StaticMeshLodVertices와 같다(그 메시 에셋의 AssetLease를 쥔 동안,
// lease 없이 연 창은 AssetManager::With 범위 안에서만). 스레드: 여는 것은 메시 Registry의 소유
// 스레드다(With 안). 읽기는 빌린 값이 그대로인 동안 어느 스레드에서도 된다.
class ROCKS_MESH_API SkinnedMeshLodVertices {
public:
    // mesh의 렌더 LOD를 연다. 렌더 데이터 전체와 그 LOD의 index·영향 값을 검사하므로 정점 수에
    // 비례하는 시간이 든다.
    //
    // 오류: 없는 LOD는 NotFound. 정점이 메모리에 없거나(정점 없이 쿠킹한 패키지 — 전용 서버, 렌더
    // 데이터가 없는 에디터 패키지) 정점·index가 0인 LOD면 Unsupported. 깨진 데이터는 CorruptData.
    static Result<SkinnedMeshLodVertices> Open(const SkeletalMesh& mesh, const Package& package,
                                               uint32 lod) noexcept;
    // 같은 일을 이미 읽은 byte로 한다(쿠킹 처리기). boneCount는 메시 뼈 수, clothing은 렌더
    // 데이터의 천 섹션이 가리키는 천 데이터(쿠킹 LOD 번호로 옮긴 값 — null 없음), data는 그 LOD의
    // data가 가리키는 byte 전체다.
    static Result<SkinnedMeshLodVertices> Open(const SkeletalMeshRenderData& renderData,
                                               usize boneCount,
                                               Span<const ClothingData* const> clothing, uint32 lod,
                                               Span<const uint8> data) noexcept;

    uint32 VertexCount() const noexcept {
        return lod_->vertexCount;
    }

    usize IndexCount() const noexcept;

    Span<const MeshRenderSection> Sections() const noexcept {
        return lod_->sections.View();
    }

    uint32 TexCoordChannels() const noexcept {
        return texCoordChannels_;
    }

    // 정점 색 stream이 있는지다. 없으면 VertexColor는 흰색이다.
    bool HasColors() const noexcept {
        return lod_->colors.vertexFormat != MeshRenderStreamNone;
    }

    // 정점당 영향 칸 수(MeshCookedInfluencesLow 또는 MeshCookedInfluencesHigh)다.
    uint32 InfluenceSlots() const noexcept {
        return lod_->influencesPerVertex;
    }

    // LOD 통합 bone map이다(영향 번호 → 메시 뼈 번호, 오름차순).
    Span<const uint16> BoneMap() const noexcept {
        return lod_->boneMap.View();
    }

    // 메시 공간 cm다(bind pose).
    Vec3 Position(uint32 vertex) const noexcept;
    // 압축을 푼 값이라 길이가 정확히 1은 아니다.
    Vec3 Normal(uint32 vertex) const noexcept;
    Vec3 Tangent(uint32 vertex) const noexcept;
    // 쌍법선은 Cross(Normal, Tangent)에 이 부호(±1)를 곱한 것이다.
    float BinormalSign(uint32 vertex) const noexcept;
    // channel은 TexCoordChannels보다 작아야 한다.
    Vec2 TexCoord(uint32 channel, uint32 vertex) const noexcept;
    Color VertexColor(uint32 vertex) const noexcept;
    // slot은 InfluenceSlots보다 작아야 한다. 무게는 [0, 1](8비트는 /255, 16비트는 /65535)이고 빈
    // 칸은 (0, 0)이다.
    SkinInfluence Influence(uint32 vertex, uint32 slot) const noexcept;
    // position은 IndexCount보다 작아야 한다. 셋씩 삼각형이고 렌더 앞면 차례다.
    uint32 Index(usize position) const noexcept;

private:
    SkinnedMeshLodVertices(const SkinnedRenderLod& lod, Span<const uint8> data) noexcept;

    // tangentBasis stream의 원소 element(0 접선, 1 법선)에서 성분 component를 푼다.
    float BasisComponent(uint32 vertex, uint32 element, uint32 component) const noexcept;

    const SkinnedRenderLod* lod_;
    const uint8* data_;
    uint32 texCoordChannels_ = 0;
    bool wideTangents_ = false;
    bool blueFirst_ = false;
    bool wideBoneIndices_ = false;
    bool wideWeights_ = false;
};

} // namespace rocks
