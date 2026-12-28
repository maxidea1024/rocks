#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>

namespace rocks {

class Package;
class StaticMesh;
struct StaticMeshRenderData;

// 정적 메시 렌더 LOD 하나의 정점과 index를 읽는 창이다. 압축한 값(접선·UV)을 풀어 준다. 메시의
// 모양을 게임 코드가 다시 쓸 때 쓴다(절차 메시로 바꾸기, 표면에 물체 뿌리기).
//
// 읽을 수 있는 것은 메모리에 있는 LOD뿐이다. 스트리밍하는 LOD의 정점은 GPU에만 있으므로, 읽을
// 메시는 StaticMesh::numStreamedLods를 0으로 쿠킹한다.
//
// 사용 예(LOD 0의 모든 정점을 본다):
//   auto lod = StaticMeshLodVertices::Open(mesh, package, 0);
//   if (!lod) { return Result<void>::Failure(lod.Error()); }
//   for (uint32 vertex = 0; vertex < lod.Value().VertexCount(); ++vertex) {
//       Scatter(lod.Value().Position(vertex), lod.Value().Normal(vertex));
//   }
//
// 번호를 받는 함수는 범위를 다시 검사하지 않는다. Index가 주는 정점 번호는 늘 범위 안이다.
//
// 수명: 메시와 byte를 빌린다. 그 메시 에셋의 AssetLease를 쥔 동안 쓴다: lease가 있는 동안 상주
// 단위는 Discard되지 않고, RefreshAssets도 새 판을 만들 뿐 lease가 쥔 판을 바꾸지
// 않는다(AssetSystem 22.9절 — Docs/Design/Plume 9.20.8절 확인). lease 없이 연 창은
// AssetManager::With 범위 안에서만 쓴다. 스레드: 여는 것은 메시 Registry의 소유 스레드다(With 안).
// 읽기는 빌린 값이 그대로인 동안(위 수명) 어느 스레드에서도 된다.
class ROCKS_MESH_API StaticMeshLodVertices {
public:
    // mesh의 렌더 LOD를 연다. 렌더 데이터 전체와 index 값을 검사하므로 정점 수에 비례하는 시간이
    // 든다.
    //
    // 오류: 없는 LOD는 NotFound. 정점이 메모리에 없으면 Unsupported다 — 스트리밍하는 LOD, 정점 없이
    // 쿠킹한 패키지(전용 서버), 렌더 데이터가 없는 에디터 패키지. 깨진 데이터는 CorruptData.
    static Result<StaticMeshLodVertices> Open(const StaticMesh& mesh, const Package& package,
                                              uint32 lod) noexcept;
    // 같은 일을 이미 읽은 byte로 한다. data는 그 LOD의 data가 가리키는 byte 전체다.
    static Result<StaticMeshLodVertices> Open(const StaticMeshRenderData& renderData, uint32 lod,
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

    // 메시 공간 cm다.
    Vec3 Position(uint32 vertex) const noexcept;
    // 압축을 푼 값이라 길이가 정확히 1은 아니다.
    Vec3 Normal(uint32 vertex) const noexcept;
    Vec3 Tangent(uint32 vertex) const noexcept;
    // 쌍법선은 Cross(Normal, Tangent)에 이 부호(±1)를 곱한 것이다.
    float BinormalSign(uint32 vertex) const noexcept;
    // channel은 TexCoordChannels보다 작아야 한다.
    Vec2 TexCoord(uint32 channel, uint32 vertex) const noexcept;
    Color VertexColor(uint32 vertex) const noexcept;
    // position은 IndexCount보다 작아야 한다. 셋씩 삼각형이고 렌더 앞면 차례다.
    uint32 Index(usize position) const noexcept;

private:
    StaticMeshLodVertices(const StaticMeshRenderLod& lod, Span<const uint8> data) noexcept;

    // tangentBasis stream의 원소 element(0 접선, 1 법선)에서 성분 component를 푼다.
    float BasisComponent(uint32 vertex, uint32 element, uint32 component) const noexcept;

    const StaticMeshRenderLod* lod_;
    const uint8* data_;
    uint32 texCoordChannels_ = 0;
    bool wideTangents_ = false;
    bool halfTexCoords_ = false;
    bool blueFirst_ = false;
};

// CPU가 읽을 수 있는(메모리에 있는) 렌더 LOD 수다. 이 LOD들은 늘 뒤쪽이다: 번호 [LOD 수 − 이 값,
// LOD 수)(UE FStaticMeshRenderData::NumInlinedLODs). 메시 LOD 스트리밍(TextureStreaming TS5) 전에는
// 모든 LOD가 상주하므로 LOD 수다(장치 없는 프로파일의 LOD처럼 data가 비어도 센다 — 그 LOD는 Open이
// Unsupported를 준다). TS5가 스트리밍 LOD 수 규칙(UE: min(스트리밍 상한, LOD 수 − 1)개의 앞 LOD)을
// 이 함수에 넣어 쓰는 쪽(Plume 메시 포트의 LOD 고르기 — 9.20.4절)이 같은 값을 본다.
//
// 사용 예:
//   const uint32 inlined = StaticMeshInlinedLodCount(mesh.renderData);
//   const uint32 firstReadable = static_cast<uint32>(mesh.renderData.lods.Size()) - inlined;
//
// 스레드: 읽기만 한다.
ROCKS_MESH_API uint32 StaticMeshInlinedLodCount(const StaticMeshRenderData& renderData) noexcept;

} // namespace rocks
