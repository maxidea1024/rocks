#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <PolyteBuild/PolyteAttachment.h>
#include <PolyteBuild/PolyteClusterSet.h>
#include <PolyteBuild/PolyteVoxelSettings.h>

// 메시 하나의 cluster 계층을 만든다(Docs/Design/Polyte 2.4절, UE FClusterDAG). 이웃한 cluster를
// 묶어 절반으로 줄이는 일을 되풀이한다. 이웃 부분끼리 서로 다른 단계를 골라도 틈이 없다.
namespace rocks {

class WorkerScheduler;

// 빌드 결과가 바뀌면 올린다(너겟 키 — 2.5절). MeshOptimizer 버전을 바꿔도 올린다.
inline constexpr uint32 PolyteBuildVersion = 10;

// 한 묶음의 cluster 수다. 목표로 나누면 상한을 넘지 않는다.
inline constexpr uint32 PolyteGroupTargetClusters = 24;
inline constexpr uint32 PolyteGroupMaxClusters = 32;

// 루트 묶음의 부모 오차다. 어떤 화면에서도 부모를 고르지 않는다(UE 1e10).
inline constexpr float PolyteRootError = 1.0e10f;

// 섹션 번호의 상한이다(삼각형마다 uint16으로 둔다).
inline constexpr uint32 PolyteMaxSections = 65536;

// 메시의 정점이다. 정점 수는 positions.Size()다.
struct PolyteSourceVertices {
    Span<const Vec3> positions;
    Span<const Vec3> normals;
    // explicitTangents가 참일 때만 본다. 부호는 쌍법선의 것이다(±1).
    Span<const Vec3> tangents;
    Span<const float> binormalSigns;
    // 채널 c의 정점 v는 texCoords[c × 정점 수 + v]다.
    uint32 texCoordChannels = 0;
    Span<const Vec2> texCoords;
    // 비어 있으면 색이 없는 메시다.
    Span<const Vec4> colors;
    // 정점마다의 영향 칸 수다(PolyteMaxInfluences 이하). 0이면 본이 움직이지 않는 메시다. 정점 v의
    // 영향 k는 bones·boneWeights[v × influencesPerVertex + k]다. 정점마다 가중치 합이 0보다 커야
    // 하고, 합의 크기는 정점마다 달라도 된다(인코딩이 맞춘다).
    uint32 influencesPerVertex = 0;
    // 메시의 본 수다. 가중치가 있는 영향의 본 번호는 이보다 작다.
    uint32 boneCount = 0;
    Span<const uint16> bones;
    Span<const uint16> boneWeights;
};

struct PolyteDagInput {
    PolyteSourceVertices vertices;
    Span<const uint32> indices;
    // 삼각형마다의 섹션 번호다. 섹션이 다른 정점은 합치지 않으므로 섹션 경계가 남는다.
    Span<const uint16> triangleSections;
    bool explicitTangents = false;
    // 거짓이면 UV를 섞지 않는다. 남은 정점은 원래 정점의 UV를 그대로 가진다.
    bool lerpUvs = true;
    // 줄이면서 잃은 넓이만큼 열린 경계를 바깥으로 민다. 멀리서 잎사귀가 사라지지 않게 한다.
    bool preserveArea = false;
    // 0보다 크면 오차를 (가장 긴 모서리 / 이 값)보다 작지 않게 한다. 모서리가 화면에서 길어지기
    // 전에 자세한 단계를 고르게 할 때 쓴다(정점을 움직이는 머티리얼).
    float maxEdgeLengthFactor = 0.0f;
    // 켜면 잎보다 거친 단계에 voxel cluster가 생길 수 있다(10장). preserveArea와 함께 켜지 않는다.
    PolyteVoxelSettings voxels;
    // 묶음을 나눠 줄일 worker다. null이면 호출 스레드 혼자 한다. 결과는 같다.
    WorkerScheduler* scheduler = nullptr;
    // 임시 배열의 할당기다. null이면 결과의 할당기다. scheduler를 주면 여러 스레드가 함께
    // 할당·해제할 수 있어야 한다.
    Allocator* scratch = nullptr;
};

// 함께 줄이는 cluster 묶음이다.
struct PolyteClusterGroup {
    // PolyteDag::groupClusters 안 자식 목록의 자리다.
    uint32 firstChild = 0;
    uint32 childCount = 0;
    // 줄여서 만든 cluster다(PolyteClusterSet::clusters 안에 이어져 있다). 루트는 0개다.
    uint32 firstParent = 0;
    uint32 parentCount = 0;
    // 자식을 감싸는 구다.
    PolyteSphere sphere;
    // 부모의 lodSphere다. 자식의 lodSphere를 모두 감싼다.
    PolyteSphere lodSphere;
    // 부모의 lodError다. 자식의 lodError보다 작지 않다. 루트는 PolyteRootError다.
    float parentLodError = 0.0f;
    // 자식의 단계 가운데 가장 큰 것이다.
    uint32 level = 0;
    bool root = false;
    // 함께 줄이는 붙임이다. PolyteDag::groupAttachments 안의 자리다. 자식 cluster 없이 붙임만 있을
    // 수도 있다.
    uint32 firstAttachment = 0;
    uint32 attachmentCount = 0;
};

// 조립 메시의 부품 하나다. 자기 cluster와 묶음은 이어져 있고 좌표는 부품 공간이다. 부품의 루트
// 묶음은 부모 오차가 PolyteRootError다: 거친 단계로 넘어가는 때는 붙임을 가진 묶음이 정한다.
struct PolyteAssemblyPart {
    uint32 firstCluster = 0;
    uint32 clusterCount = 0;
    uint32 firstGroup = 0;
    uint32 groupCount = 0;
    // 입력의 부품 번호다. 바탕 메시에 넣거나 붙임이 없는 부품은 결과에 없으므로 번호가 다를 수
    // 있다.
    uint32 source = 0;
    uint32 rootClusters = 0;
    // 붙임 가운데 끝까지 거친 단계로 합쳐지지 않은 것이다. 멀리서도 부품의 뿌리로 그린다.
    uint32 unmergedAttachments = 0;
    uint32 leafTriangles = 0;
};

// 계층 전체다. 묶음은 자식이 먼저 나오는 차례이고 루트 묶음이 끝에 모여 있다. 조립 메시는 부품의
// 계층이 부품 차례로 앞에 있고, 그 뒤에 바탕 메시와 거친 단계의 계층이 있다.
//
// 그릴 cluster를 고르는 규칙: cluster의 (lodSphere, lodError)는 충분히 작고 그 묶음의
// (lodSphere, parentLodError)는 그렇지 않은 cluster를 그린다. 구와 오차가 위로 갈수록 줄지 않으므로
// 어느 자리든 정확히 한 단계만 고른다. 잎보다 자세한 것은 없으므로 잎은 늘 충분히 작다고 본다(자른
// 계층의 잎은 lodError가 0이 아니다).
struct PolyteDag {
    explicit PolyteDag(Allocator& allocator) noexcept
        : set(allocator), groups(allocator), groupClusters(allocator), parts(allocator),
          attachments(allocator), groupAttachments(allocator) {
    }

    Span<const uint32> Children(const PolyteClusterGroup& group) const noexcept {
        return groupClusters.View().Slice(group.firstChild, group.childCount);
    }

    // 묶음이 가진 붙임의 번호다.
    Span<const uint32> Attachments(const PolyteClusterGroup& group) const noexcept {
        return groupAttachments.View().Slice(group.firstAttachment, group.attachmentCount);
    }

    // 부품의 것이 아닌 첫 묶음이다.
    uint32 FirstMeshGroup() const noexcept {
        return parts.IsEmpty() ? 0 : parts.Last().firstGroup + parts.Last().groupCount;
    }

    // 묶음과 cluster를 가진 부품의 번호다. 부품의 것이 아니면 parts.Size()다.
    ROCKS_POLYTEBUILD_API uint32 PartOfGroup(uint32 group) const noexcept;
    ROCKS_POLYTEBUILD_API uint32 PartOfCluster(uint32 cluster) const noexcept;

    PolyteClusterSet set;
    Array<PolyteClusterGroup> groups;
    Array<uint32> groupClusters;
    // 조립 메시가 아니면 셋 모두 비어 있다.
    Array<PolyteAssemblyPart> parts;
    Array<PolyteAttachment> attachments;
    Array<uint32> groupAttachments;
    // 잎 cluster의 상자와 넓이(cm²), 삼각형 수다. 상대 오차의 기준 길이에 쓴다. 붙임은 놓인
    // 자리마다 센다.
    Vec3 boxMin{};
    Vec3 boxMax{};
    double surfaceArea = 0.0;
    uint64 leafTriangles = 0;
    // 메시의 본 수다. 본이 움직이지 않는 메시는 0이다.
    uint32 boneCount = 0;
    // 루트 cluster 수다. 합쳐지지 않은 붙임은 부품의 뿌리 수만큼 센다. 1이 보통이다. 크면 멀리 있을
    // 때에도 그만큼 그려야 한다.
    uint32 rootClusters = 0;
};

// 계층을 만들지 못한 까닭이다.
enum class PolyteDagIssue : uint8 {
    None,
    // 한 cluster에 섹션이 PolyteClusterMaxSections개를 넘게 모였다.
    TooManyMaterials
};

// 메시의 계층을 만든다. 꼭짓점 둘이 같은 자리인 삼각형은 뺀다. 남는 삼각형이 없으면 빈 계층으로
// 성공한다. 같은 입력이면 결과가 bit까지 같다.
//
// voxels를 켠 계층에서 voxel cluster의 자식은 어느 쪽이든 될 수 있고, 삼각형 cluster의 자식은 늘
// 삼각형이다. 그래서 잎은 늘 삼각형이다.
//
// 스레드: 여러 스레드가 서로 다른 out으로 함께 불러도 된다.
// 오류: voxels의 값이 틀림(광선 0개, 음수이거나 유한하지 않은 rayBackUp), preserveArea와 voxels를
// 함께 켬, 배열 크기가 맞지 않음, 정점 수를 넘는 index, 유한하지 않은 위치·속성이면
// InvalidArgument, 섹션이 지나치게 많으면 Unsupported(issue가 TooManyMaterials), 할당 실패는 그
// 오류다. 실패하면 out은 그대로다.
//
// 사용 예:
//   PolyteDagInput input;
//   input.vertices.positions = built.positions.View();
//   input.vertices.normals = built.normals.View();
//   input.indices = built.indices.View();
//   input.triangleSections = sections.View();
//   PolyteDag dag(allocator);
//   PolyteDagIssue issue = PolyteDagIssue::None;
//   if (auto done = BuildPolyteDag(input, dag, &issue); !done) { return done; }
ROCKS_POLYTEBUILD_API Result<void> BuildPolyteDag(const PolyteDagInput& input, PolyteDag& out,
                                                  PolyteDagIssue* issue = nullptr) noexcept;

} // namespace rocks
