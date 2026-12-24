#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <PolyteBuild/PolyteDag.h>

// cluster 계층을 GPU가 읽는 page와 계층 노드로 바꾼다(Docs/Design/Polyte 3.2–3.4절, UE
// Nanite::Encode). 비트 배치는 Engine/Shaders/Shared/PolyteLayout.h에 있다.
namespace rocks {

// positionPrecision이 이 값이면 메시의 촘촘함에서 고른다.
inline constexpr int32 PolyteAutoPositionPrecision = NumericLimits<int32>::Min();

struct PolyteEncodeSettings {
    // 위치 격자의 간격이 2^-positionPrecision cm다. −20–43으로 자르고, 한 cluster가 축마다 21 bit에
    // 들지 않으면 낮춘다.
    int32 positionPrecision = PolyteAutoPositionPrecision;
    // 법선 축마다의 bit 수(2–15)와 tangent 각의 bit 수(1–12)다. 음수면 8과 7이다.
    int32 normalPrecision = -1;
    int32 tangentPrecision = -1;
    // 늘 올려 둘 크기(KiB)다. 32 KiB 단위로 올리고 적어도 page 하나다.
    uint32 minimumResidencyKb = 0;
    // 여러 스레드로 나눌 때 쓴다(null이면 이 스레드에서 한다). 결과는 같다.
    WorkerScheduler* scheduler = nullptr;
    // 임시 배열을 두는 할당기다. scheduler를 쓰면 스레드에 안전해야 한다. null이면 out의 할당기다.
    Allocator* scratch = nullptr;
};

// page 하나다. 번호가 작을수록 거친 cluster가 들고, 앞의 rootPageCount개는 늘 올라와 있다.
struct PolyteEncodedPage {
    // PolyteEncodedMesh::pageWords 안 자리다.
    uint32 firstWord = 0;
    uint32 wordCount = 0;
    uint32 clusterCount = 0;
    // 이 page에 든 묶음 조각이다(PolyteEncodedMesh::parts).
    uint32 firstPart = 0;
    uint32 partCount = 0;
    // 먼저 올라와 있어야 하는 page다(PolyteEncodedMesh::pageDependencies). 늘 자기보다 작은
    // 번호이고 루트 page는 적지 않는다.
    uint32 firstDependency = 0;
    uint32 dependencyCount = 0;
};

// 묶음의 cluster 가운데 한 page에 든 것이다. 계층의 잎 칸 하나가 조각 하나를 가리킨다.
struct PolyteEncodedPart {
    uint32 group = 0;
    uint32 page = 0;
    uint32 firstCluster = 0;
    uint32 clusterCount = 0;
    // 노드 번호 × 4 + 칸이다.
    uint32 hierarchySlot = 0;
};

// 함께 올라와야 그릴 수 있는 cluster 묶음이다. 조각이 모두 올라오면 부모는 더는 잎이 아니다.
struct PolyteEncodedGroup {
    uint32 firstPart = 0;
    uint32 partCount = 0;
    // 이 묶음을 대신하는 거친 cluster다(PolyteEncodedMesh::groupParents).
    uint32 firstParent = 0;
    uint32 parentCount = 0;
};

// cluster 하나의 자리를 uint 하나에 적는다: page << 12 | page 안 번호다.
inline constexpr uint32 PolytePlacePageShift = 12;
inline constexpr uint32 PolytePlaceClusterMask = (1u << PolytePlacePageShift) - 1u;

struct PolyteEncodedMesh {
    explicit PolyteEncodedMesh(Allocator& allocator) noexcept
        : pageWords(allocator), pages(allocator), pageDependencies(allocator), parts(allocator),
          groups(allocator), groupParents(allocator), hierarchyWords(allocator) {
    }

    Span<const uint32> PageWords(const PolyteEncodedPage& page) const noexcept {
        return pageWords.View().Slice(page.firstWord, page.wordCount);
    }

    PolyteVertexFormat format;
    int32 positionPrecision = 0;
    uint32 normalBits = 0;
    uint32 tangentBits = 0;
    uint32 rootPageCount = 0;
    Array<uint32> pageWords;
    Array<PolyteEncodedPage> pages;
    Array<uint32> pageDependencies;
    Array<PolyteEncodedPart> parts;
    Array<PolyteEncodedGroup> groups;
    Array<uint32> groupParents;
    // 노드마다 uint 56개이고 0번이 뿌리다.
    Array<uint32> hierarchyWords;
    // 뿌리에서 가장 깊은 잎 칸까지의 노드 수다.
    uint32 hierarchyDepth = 0;
    uint32 clusterCount = 0;
    // 정점 번호를 창 안에 두려고 더한 정점 수다.
    uint32 repeatedVertices = 0;
};

enum class PolyteEncodeIssue : uint8 {
    None,
    // page나 계층 노드가 65536개를 넘는다.
    TooLarge,
    // 가장 낮은 정밀도에서도 위치가 격자에 들지 않는다.
    PositionRange
};

// 계층을 인코딩한다. 같은 입력은 스레드 수와 기계에 관계없이 같은 결과다. out의 앞 내용은 버린다.
//
// 사용 예:
//   PolyteEncodedMesh encoded(allocator);
//   PolyteEncodeIssue issue = PolyteEncodeIssue::None;
//   if (auto done = EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded, &issue); !done) {
//       return done;
//   }
//
// 오류: 할당 실패, 빈 계층이면 InvalidArgument, issue가 TooLarge면 CapacityExceeded,
// PositionRange면 Overflow다.
ROCKS_POLYTEBUILD_API Result<void> EncodePolyteDag(const PolyteDag& dag,
                                                   const PolyteEncodeSettings& settings,
                                                   PolyteEncodedMesh& out,
                                                   PolyteEncodeIssue* issue = nullptr) noexcept;

} // namespace rocks
