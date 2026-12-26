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

// index 구간 하나다. 번호가 머티리얼 슬롯이다.
struct SceneMeshSection {
    uint32 firstIndex = 0;
    uint32 triangleCount = 0;
};

// SceneMesh를 만드는 값이다(부르는 동안만 빌린다).
struct SceneMeshDesc {
    Span<const SceneMeshVertex> vertices;
    // 삼각형마다 셋이다. 앞면 방향은 정적 메시와 같다(UE 좌표).
    Span<const uint32> indices;
    // 비어 있으면 전체가 section 하나다.
    Span<const SceneMeshSection> sections;
};

// 실행 중 만드는 장면 메시다(Docs/Design/UiToolkit 53.11.7절 UH6e2). 만든 뒤에는 바뀌지 않는다.
// 모양이 바뀌면 새로 만들어 컴포넌트에 넣는다. 렌더 버퍼는 장면 연결(RenderSceneConnection)이 첫
// 사용자 때 올리고 마지막 사용자가 놓은 뒤 지운다.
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
// 수명: SharedPtr로 쥔다. 그리는 동안은 연결도 쥔다. 스레드: 만든 뒤에는 읽기만 하므로 어느
// 스레드에서도 읽을 수 있다.
class ROCKS_WORLDINTEGRATION_API SceneMesh {
    // TryCreate만 만든다(SharedPtr::TryMake가 생성자를 부를 수 있게 공개 생성자에 key를 받는다).
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    // 렌더 메시 stream 수다(위치, tangent, 법선, UV, 색).
    static constexpr uint32 StreamCount = 5;

    // 오류: 정점·index·삼각형이 없음, index 수가 3의 배수가 아님, 정점 범위 밖 index, index 범위 밖
    // section, 유한하지 않은 값, 길이가 0인 tangent·법선이면 InvalidArgument. 크기가 32 bit를
    // 넘으면 CapacityExceeded. 할당 실패.
    static Result<SharedPtr<SceneMesh>> TryCreate(const SceneMeshDesc& desc) noexcept;

    SceneMesh(ConstructionKey, Allocator& allocator) noexcept;
    ~SceneMesh() noexcept = default;
    SceneMesh(const SceneMesh&) = delete;
    SceneMesh& operator=(const SceneMesh&) = delete;

    // 정점 위치의 상자와, 그 중심에서 가장 먼 정점까지의 구다.
    const MeshBounds& Bounds() const noexcept {
        return bounds_;
    }

    uint32 SectionCount() const noexcept {
        return static_cast<uint32>(sections_.Size());
    }

    uint32 VertexCount() const noexcept {
        return vertexCount_;
    }

    // 렌더 버퍼 하나에 그대로 올리는 byte다.
    Span<const uint8> BufferBytes() const noexcept {
        return bytes_.View();
    }

    // buffer에 BufferBytes가 올라 있을 때의 렌더 메시 기술이다. streams와 section span은 streams와
    // 이 객체를 가리킨다(둘 다 desc보다 오래 산다).
    render::RenderMeshDesc
    MakeRenderDesc(render::RenderBufferRef buffer,
                   render::RenderVertexStreamDesc (&streams)[StreamCount]) const noexcept;

private:
    Result<void> Build(const SceneMeshDesc& desc) noexcept;

    Array<uint8> bytes_;
    Array<render::RenderMeshSection> sections_;
    MeshBounds bounds_;
    uint32 vertexCount_ = 0;
};

} // namespace rocks
