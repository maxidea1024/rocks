#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMeshCards.h>
#include <MeshRepresentation/MeshDistanceFieldBuild.h>
#include <Task/WorkerScheduler.h>

// 메시 카드를 만든다(Docs/Design/Renderer 37.5e절, 단계 RD3a).
namespace rocks {

// 빌드 규칙의 버전이다. 같은 입력의 결과가 바뀌면 올린다(쿠킹 너겟 키).
inline constexpr uint32 MeshCardBuildVersion = 1;

struct MeshCardInput {
    // LOD 하나의 정점 위치(메시 공간 cm)와 삼각형 index다. 앞면은 Cross(c − a, b − a) 쪽이다.
    Span<const Vec3> positions;
    Span<const uint32> indices;
    // included는 카드로 덮을지다(반투명 섹션도 덮는다).
    Span<const MeshDistanceFieldSection> sections;
    // 거리장의 상자(MeshDistanceFieldResult::bounds)다. 카드는 이 상자 안만 덮는다.
    Box<double> bounds;
    // 모든 삼각형을 양면으로 본다(메시 설정).
    bool asIfTwoSided = false;
    // 카드 수의 상한이다(StaticMeshMaxCards까지).
    uint32 maxCards = 12;
    // 방향을 worker와 나눌 scheduler와 그 임시 메모리다. scheduler가 없으면 호출 스레드가 다 한다.
    // 결과는 어느 쪽이든 같다.
    WorkerScheduler* scheduler = nullptr;
    Allocator* scratch = nullptr;
};

// 카드를 만든다. 덮을 표면이 없거나 maxCards가 0이면 성공하고 result가 비어 있다. 같은 입력이면
// 스레드 수와 기계에 무관하게 같은 값이다. 오류: 구간·index가 범위 밖이거나 상자가 유효하지 않거나
// maxCards가 상한을 넘으면 InvalidArgument(result는 비어 있다), 할당 실패.
//
// 사용 예:
//   MeshCardInput input;
//   input.positions = positions.View();
//   input.indices = indices.View();
//   input.sections = sections.View();
//   input.bounds = field.bounds;
//   StaticMeshCards cards(allocator);
//   if (auto built = BuildMeshCards(input, cards); !built) { return built; }
ROCKS_MESHREPRESENTATION_API Result<void> BuildMeshCards(const MeshCardInput& input,
                                                         StaticMeshCards& result) noexcept;

} // namespace rocks
