#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshBounds.h>
#include <RenderData/RenderMeshDesc.h>

namespace rocks {

// 실행 중 만드는 장면 메시의 정점 하나다(컴포넌트 로컬 공간, cm).
struct SceneMeshVertex {
    Vec3 position;
    Vec3 tangent{1.0f, 0.0f, 0.0f};
    Vec3 normal{0.0f, 0.0f, 1.0f};
    // 쌍법선 방향이다(cross(normal, tangent)에 곱한다 — 1 또는 −1).
    float bitangentSign = 1.0f;
    Vec2 uv;
    Color color{255, 255, 255, 255};
};

// index 구간 하나다. 번호가 머티리얼 슬롯이다. 삼각형이 없어도 된다(그리지 않는다).
struct SceneMeshSection {
    uint32 firstIndex = 0;
    uint32 triangleCount = 0;
};

// SceneMesh를 만드는 값이다(부르는 동안만 빌린다).
struct SceneMeshDesc {
    // SceneMeshVertex::uv 다음의 UV 채널 수다.
    static constexpr usize MaxExtraUvs = 3;

    Span<const SceneMeshVertex> vertices;
    // UV 채널 1–3이다. 저마다 비었거나 정점 수와 같다. 앞 채널을 비우고 뒤 채널을 넣을 수 없다.
    Span<const Vec2> extraUvs[MaxExtraUvs];
    // 삼각형마다 셋이다. 앞면 방향은 정적 메시와 같다(UE 좌표).
    Span<const uint32> indices;
    // 비어 있으면 전체가 section 하나다.
    Span<const SceneMeshSection> sections;
};

// 이어진 정점들이다.
struct SceneMeshVertexRange {
    uint32 first = 0;
    uint32 count = 0;
};

// 실행 중 만드는 장면 메시다(Docs/Design/UiToolkit 53.11.7절 UH6e2, DynamicMesh 4.4절). 만든 뒤에는
// 정점 값(UpdateVertices)과 구간 보이기(SetSectionVisible)만 바꾼다. 정점 수나 삼각형이 바뀌면 새로
// 만들어 컴포넌트에 넣는다. 렌더 버퍼는 장면 연결(RenderSceneConnection)이 첫 사용자 때 올리고
// 마지막 사용자가 놓은 뒤 지운다.
//
// 사용 예(파생 컴포넌트 — MeshComponent::RuntimeMesh가 mesh_를 돌려준다):
//   const SceneMeshVertex vertices[] = {...};
//   const uint32 indices[] = {0, 1, 2, 0, 2, 3};
//   SceneMeshDesc desc;
//   desc.vertices = vertices;
//   desc.indices = indices;
//   auto made = SceneMesh::TryCreate(desc);
//   if (made) { mesh_ = Move(made.Value()); MarkRenderStateDirtyIfPresent(); }
//
// 사용 예(물결 — 프레임마다 정점만 바꾼다. 장면이 스스로 알아채므로 렌더 상태를 건드리지 않는다):
//   vertices[2].position.z = height;
//   (void)mesh_->UpdateVertices(0, vertices);
//
// 수명: SharedPtr로 쥔다. 그리는 동안은 연결도 쥔다. 스레드: 게임 스레드 전용이다.
class ROCKS_WORLDINTEGRATION_API SceneMesh {
    // TryCreate만 만든다(SharedPtr::TryMake가 생성자를 부를 수 있게 공개 생성자에 key를 받는다).
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    // 렌더 메시 stream의 최대 수다(위치, tangent, 법선, UV 0·1, 색, UV 2·3).
    static constexpr uint32 MaxStreams = 6;
    // UpdateByteRanges가 주는 구간의 최대 수다(위치, tangent·법선, UV 0·1, 색, UV 2·3).
    static constexpr uint32 MaxUpdateRanges = 5;

    // 이만한 메시의 BufferBytes 크기다. uvCount는 1–4다. TryCreate가 받는 상한은 32 bit다. 큰
    // 메시를 만들기 전에 물어볼 때 쓴다.
    static uint64 BufferSize(uint64 vertexCount, uint32 uvCount, uint64 indexCount) noexcept;

    // 오류: 정점·index·삼각형이 없음, index 수가 3의 배수가 아님, 정점 범위 밖 index, index 범위 밖
    // section, 유한하지 않은 값, 길이가 0인 tangent·법선, 규칙에 어긋난 extraUvs면 InvalidArgument.
    // 크기가 32 bit를 넘으면 CapacityExceeded. 할당 실패.
    static Result<SharedPtr<SceneMesh>> TryCreate(const SceneMeshDesc& desc) noexcept;

    SceneMesh(ConstructionKey, Allocator& allocator) noexcept;
    ~SceneMesh() noexcept = default;
    SceneMesh(const SceneMesh&) = delete;
    SceneMesh& operator=(const SceneMesh&) = delete;

    // firstVertex부터 이어진 정점의 값을 모두 바꾼다. extraUvs는 만들 때와 같은 채널이 vertices와
    // 같은 수로 있어야 한다. 빈 vertices는 아무 일도 하지 않는다. 오류(메시는 그대로다): 정점 범위
    // 밖, 채널이 다름, 유한하지 않은 값, 길이가 0인 tangent·법선이면 InvalidArgument.
    Result<void>
    UpdateVertices(uint32 firstVertex, Span<const SceneMeshVertex> vertices,
                   const Span<const Vec2> (&extraUvs)[SceneMeshDesc::MaxExtraUvs]) noexcept;
    // UV가 하나인 메시용이다.
    Result<void> UpdateVertices(uint32 firstVertex, Span<const SceneMeshVertex> vertices) noexcept;

    // UpdateVertices가 바꿀 때마다 1씩 커진다. 0은 만든 그대로다.
    uint64 VertexRevision() const noexcept {
        return vertexRevision_;
    }

    // 판 번호 since 뒤에 바뀐 정점을 모두 담은 범위다. 바뀐 것이 없으면 비었고, 오래된 판이면 정점
    // 전체다.
    SceneMeshVertexRange VerticesChangedSince(uint64 since) const noexcept;

    // 지금까지 바뀐 정점을 모두 읽었다고 알린다. 다음 변경부터 범위를 새로 모은다. 연결이 버퍼에
    // 올린 뒤에 부른다. 부르지 않으면 범위가 커지기만 한다.
    void AcknowledgeVertexChanges() noexcept {
        changesAcknowledged_ = true;
    }

    // section의 그리기를 끄고 켠다. 없는 번호면 InvalidArgument다.
    Result<void> SetSectionVisible(uint32 section, bool visible) noexcept;
    // 삼각형이 없는 section과 없는 번호는 거짓이다.
    bool IsSectionVisible(uint32 section) const noexcept;

    // 보이는 section이 달라질 때마다 1씩 커진다. 0이면 모두 보인다.
    uint64 VisibilityRevision() const noexcept {
        return visibilityRevision_;
    }

    // 정점 위치의 상자와, 그 중심에서 가장 먼 정점까지의 구다.
    // 정점을 바꾼 뒤 처음 부를 때 다시 센다. 한 프레임에 여러 구간을 바꿔도 한 번만 센다.
    const MeshBounds& Bounds() const noexcept;

    uint32 SectionCount() const noexcept {
        return static_cast<uint32>(sections_.Size());
    }

    uint32 VertexCount() const noexcept {
        return vertexCount_;
    }

    // UV 채널 수다(1–4).
    uint32 UvCount() const noexcept {
        return uvCount_;
    }

    render::RenderLocalBounds RenderBounds() const noexcept;

    // 렌더 버퍼 하나에 그대로 올리는 byte다.
    Span<const uint8> BufferBytes() const noexcept {
        return bytes_.View();
    }

    // 버퍼 안의 이어진 byte다.
    struct ByteRange {
        uint32 offset = 0;
        uint32 size = 0;
    };

    // vertices의 값이 놓인 BufferBytes의 구간들이다. 돌려주는 값은 구간 수다. 정점 전체면 하나다.
    uint32 UpdateByteRanges(SceneMeshVertexRange vertices,
                            ByteRange (&ranges)[MaxUpdateRanges]) const noexcept;

    // buffer에 BufferBytes가 올라 있을 때의 렌더 메시 기술이다. streams와 section span은 streams와
    // 이 객체를 가리킨다(둘 다 desc보다 오래 산다).
    render::RenderMeshDesc
    MakeRenderDesc(render::RenderBufferRef buffer,
                   render::RenderVertexStreamDesc (&streams)[MaxStreams]) const noexcept;

private:
    // 정점 값 한 종류가 이어진 버퍼 구간이다.
    struct Plane {
        uint32 offset = 0;
        // 정점 하나의 byte다.
        uint32 stride = 0;
    };

    Result<void> Build(const SceneMeshDesc& desc) noexcept;
    Result<void> BuildSections(const SceneMeshDesc& desc) noexcept;
    // 채널 수와 정점 수에서 배치를 정한다. 크기는 BufferSize로 먼저 확인한다.
    void LayOutPlanes(uint32 vertexCount) noexcept;
    void WriteVertices(uint32 firstVertex, Span<const SceneMeshVertex> vertices,
                       const Span<const Vec2> (&extraUvs)[SceneMeshDesc::MaxExtraUvs]) noexcept;
    // 버퍼에 담은 위치로 경계를 센다.
    MeshBounds MeasureBounds() const noexcept;
    Vec3d PositionAt(uint32 vertex) const noexcept;

    Array<uint8> bytes_;
    Array<render::RenderMeshSection> sections_;
    // SetSectionVisible로 끈 section이다(sections_와 길이가 같다).
    Array<bool> hidden_;
    // Bounds가 필요할 때 채운다. 게임 스레드만 쓰므로 잠그지 않는다.
    mutable MeshBounds bounds_;
    mutable bool boundsStale_ = true;
    uint32 vertexCount_ = 0;
    uint32 uvCount_ = 1;
    Plane positions_;
    // tangent와 법선이다.
    Plane basis_;
    Plane firstUvs_;
    Plane colors_;
    // UV 2·3이다(채널이 둘 이하면 stride가 0이다).
    Plane secondUvs_;
    uint32 indexOffset_ = 0;
    uint64 vertexRevision_ = 0;
    uint64 visibilityRevision_ = 0;
    // changeBase_ 판 뒤에 바뀐 정점을 모은 범위다.
    uint64 changeBase_ = 0;
    SceneMeshVertexRange changed_;
    bool changesAcknowledged_ = true;
};

} // namespace rocks
