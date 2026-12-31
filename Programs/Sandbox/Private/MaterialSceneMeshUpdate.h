#pragma once

#include "MaterialSceneSkinned.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderInstanceMeshPrepare.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>

// 장면 MU(인스턴스를 유지한 메시 교체 — Docs/Design/Renderer 53.14절 FU14)다. 바닥 위의 움직이는
// 상자, 마스크 상자, 자세가 바뀌는 기둥을 광선 추적 그림자가 있는 방향광으로 그린다. 물체마다
// 모양이 완전히 같은 메시가 둘 있어, 바꾸어도 화면이 달라질 까닭이 없다. 같은 프레임들을 세
// 방법으로 그린다.
//
// - Kept: 메시를 바꾸지 않는다. 다른 둘의 답이다.
// - Updated: 준비 요청이 끝날 때마다 메시를 바꾼다. 프레임마다 색, velocity, 카드 캡처 수가 Kept와
//   같아야 한다.
// - Replaced: 같은 일을 인스턴스를 빼고 넣어서 한다. Kept와 달라야 한다. 같으면 이 시험이 끊김을
//   보지 못하는 것이다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId MeshUpdateSceneId{87, 1, 0};
inline constexpr rocks::IntVec2 MeshUpdateSceneSize{160, 120};
inline constexpr rocks::uint32 MeshUpdateSceneFrames = 28;

enum class MeshUpdateSceneMode : rocks::uint8 {
    Kept,
    Updated,
    Replaced,
    Count
};

// 호출자가 이 순서로 메시를 준다. 번호가 RenderMeshId의 자리다.
enum class MeshUpdateSceneMesh : rocks::uint8 {
    // 한 변 100 cm인 cube다.
    Cube,
    // 같은 cube의 index를 반으로 나눈 섹션 둘이다.
    SplitCube,
    // 같은 cube를 한 번 더 올린 것이다.
    CopiedCube,
    // 장면 W의 기둥이다.
    Column,
    // 같은 기둥이고 본의 순서가 거꾸로다.
    ReversedColumn,
    Count
};

inline constexpr rocks::uint32 MeshUpdateSceneMeshCount =
    static_cast<rocks::uint32>(MeshUpdateSceneMesh::Count);

constexpr rocks::render::RenderMeshId MeshUpdateSceneMeshId(MeshUpdateSceneMesh mesh) noexcept {
    return rocks::render::RenderMeshId{rocks::SlotHandle{static_cast<rocks::uint32>(mesh), 1}};
}

enum class MeshUpdateSceneObject : rocks::uint8 {
    Floor,
    MovingBox,
    MaskedBox,
    Column,
    Count
};

inline constexpr rocks::uint32 MeshUpdateSceneObjectCount =
    static_cast<rocks::uint32>(MeshUpdateSceneObject::Count);

// 기둥 하나의 정점과 index다. 정점의 다섯 stream이 한 버퍼에 이어진다.
struct MeshUpdateSceneColumn {
    explicit MeshUpdateSceneColumn(rocks::Allocator& allocator) noexcept
        : vertices(allocator), indices(allocator) {
    }

    // reversed면 본 번호를 거꾸로 적는다. frontSign은 앞면의 감김 부호다. 할당에 실패하면 거짓이다.
    bool Build(bool reversed, double frontSign) noexcept;

    // 이 기둥을 담은 버퍼로 메시를 적는다. desc가 이 객체의 streams와 section을 가리킨다.
    rocks::render::RenderMeshDesc Describe(rocks::render::RenderBufferRef vertexBuffer,
                                           rocks::render::RenderBufferRef indexBuffer) noexcept;

    rocks::Array<rocks::uint8> vertices;
    rocks::Array<rocks::uint16> indices;
    rocks::uint32 vertexCount = 0;
    rocks::uint64 normals = 0;
    rocks::uint64 texCoords = 0;
    rocks::uint64 boneIndices = 0;
    rocks::uint64 boneWeights = 0;
    rocks::render::RenderVertexStreamDesc streams[6];
    rocks::render::RenderMeshSection section;
};

// 한 방법으로 그리는 동안 프레임마다 장면에 보낼 변경을 만든다.
//
// 사용 예:
//   MeshUpdateScene scene(allocator, MeshUpdateSceneMode::Updated, opaque, masked);
//   for (uint32 frame = 0; frame < MeshUpdateSceneFrames; ++frame) {
//       if (!scene.Fill(frame, packet.changes)) { ... }
//       ... packet을 적용하고 그린다 ...
//   }
//
// Fill이 채운 목록은 다음 Fill까지 이 객체의 칸을 가리킨다.
class MeshUpdateScene {
public:
    MeshUpdateScene(rocks::Allocator& allocator, MeshUpdateSceneMode mode,
                    rocks::render::RenderMaterialId opaque,
                    rocks::render::RenderMaterialId masked) noexcept;

    MeshUpdateScene(const MeshUpdateScene&) = delete;
    MeshUpdateScene& operator=(const MeshUpdateScene&) = delete;

    // 할당에 실패했거나 준비 요청이 실패로 끝났으면 거짓이다.
    bool Fill(rocks::uint32 frame, rocks::render::SceneChangeList& changes) noexcept;

    // 물체들의 메시를 바꾼 횟수다.
    rocks::uint32 SwapCount() const noexcept {
        return swapCount_;
    }

private:
    // 카드에 찍는 상자들이다. 기둥은 스킨 메시라 간접 메시가 없다.
    static constexpr rocks::uint32 BoxCount = 2;
    // 바닥은 바꾸지 않는다.
    static constexpr rocks::uint32 FirstSwapped = 1;
    static constexpr rocks::uint32 SwappedCount = MeshUpdateSceneObjectCount - FirstSwapped;
    static constexpr rocks::uint32 MaxSections = 2;

    bool SwapsNow(rocks::uint32 frame, bool& failed) const noexcept;
    bool RequestPrepares(rocks::render::SceneChangeList& changes) noexcept;
    void FillIndirectMeshes(rocks::render::SceneChangeList& changes) noexcept;
    void FillPose(rocks::uint32 frame, bool swaps,
                  rocks::render::SceneChangeList& changes) noexcept;
    rocks::render::RenderInstanceId IdOf(rocks::uint32 object) const noexcept;
    rocks::render::RenderMeshId MeshOf(rocks::uint32 object, rocks::uint32 variant) const noexcept;
    rocks::Span<const rocks::render::RenderMaterialId>
    MaterialsOf(rocks::uint32 object, rocks::uint32 variant) const noexcept;

    rocks::Allocator* allocator_;
    MeshUpdateSceneMode mode_;
    rocks::render::RenderMaterialId materials_[MeshUpdateSceneObjectCount][MaxSections];
    // 지금 그리는 메시가 둘 가운데 어느 것인가다.
    rocks::uint32 variant_ = 0;
    // 빼고 넣을 때마다 오르는 인스턴스 세대다.
    rocks::uint32 generation_ = 1;
    rocks::uint32 swapCount_ = 0;
    rocks::SharedPtr<rocks::render::RenderMeshPrepare> prepares_[SwappedCount];
    rocks::render::RenderInstanceMeshPrepare requests_[SwappedCount];
    rocks::render::RenderInstanceMeshUpdate updates_[SwappedCount];
    rocks::render::RenderInstanceId removes_[SwappedCount];
    rocks::render::RenderInstanceAdd adds_[MeshUpdateSceneObjectCount];
    rocks::render::RenderInstanceIndirectMesh indirectMeshes_[BoxCount];
    rocks::render::RenderInstanceTransform moved_;
    rocks::render::RenderSkinBone bones_[SkinnedSceneBones];
    rocks::render::RenderSkinBone previousBones_[SkinnedSceneBones];
    rocks::render::RenderSkinPose pose_;
};

// 한 방법으로 그린 결과다.
struct MeshUpdateSceneRun {
    explicit MeshUpdateSceneRun(rocks::Allocator& allocator) noexcept
        : color(allocator), velocity(allocator) {
    }

    // 프레임 순으로 이은 장면 색(RGBA16Float)과 velocity(RG16Float)다.
    rocks::Array<rocks::uint8> color;
    rocks::Array<rocks::uint8> velocity;
    // 프레임마다 찍은 카드 수다.
    rocks::usize captures[MeshUpdateSceneFrames] = {};
    rocks::uint32 swapCount = 0;
};

rocks::render::ViewDesc MakeMeshUpdateSceneView(rocks::uint32 frame) noexcept;
rocks::render::RenderLightDesc MeshUpdateSceneLight() noexcept;

using MeshUpdateSceneCheck = void (*)(bool, const char*) noexcept;

// runs는 MeshUpdateSceneMode 순이다. tracesRays는 광선 추적 그림자를 그린 장치인가, hasCards는
// surface cache에 카드를 찍은 장치인가다.
void CheckMeshUpdateScene(rocks::Span<const MeshUpdateSceneRun* const> runs, bool tracesRays,
                          bool hasCards, MeshUpdateSceneCheck check) noexcept;

} // namespace sandbox
