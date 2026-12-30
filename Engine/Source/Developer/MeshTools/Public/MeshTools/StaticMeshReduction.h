#pragma once

#include <Core/Result.h>
#include <Mesh/Common/MeshReductionSettings.h>
#include <MeshTools/StaticMeshBuilder.h>

// 정적 메시 LOD 축소다(Docs/Design/MeshAnimationAssets 5.7.1절, UE
// FQuadricSimplifierMeshReduction).
namespace rocks {

// 축소의 결과 bit가 바뀌면 올린다(쿠킹·굽기 키가 쓴다).
inline constexpr uint32 StaticMeshReductionVersion = 1;

// 줄이지 않는 하한이다(UE — 작은 메시가 윤곽을 잃지 않게).
inline constexpr uint32 StaticMeshReductionMinTriangles = 64;
inline constexpr uint32 StaticMeshReductionMinVertices = 4;

// 빌드 결과 base를 settings만큼 줄인 LOD를 out에 만든다.
//
// - 삼각형 목표는 삼각형 수 × percentTriangles를 올림한 값과 maxTriangles 가운데 작은 쪽이고, 정점
//   목표도 같다. terminationCriterion이 고른 목표까지 줄인다. Any면 두 목표를 모두 맞춘다.
// - 위치·법선·tangent·색·UV의 오차를 함께 재서 가장 덜 달라지는 모서리부터 없앤다. 먼저 UV와
//   법선의 경계를 지키며 줄이고, 그래서는 목표에 못 미칠 때만 경계를 넘는다. 머티리얼 경계는 늘
//   지킨다.
// - 섹션은 base와 수·차례·머티리얼이 같다. 삼각형이 모두 없어진 섹션은 삼각형 0으로 남는다.
// - weldingThreshold가 0보다 크면 축마다 그 거리 안에 있는 정점의 위치를 먼저 합친다.
// - out.maxDeviation에 base와 달라진 정도(cm)를 쓴다. 자동 LOD 화면 크기가 이 값을 쓴다.
// - settings가 base를 줄이지 않으면(IsMeshReductionActive) base의 사본이고 maxDeviation은 0이다.
//   줄인 결과가 삼각형 0이어도 그렇다.
//
// 라이트맵 UV를 새로 만들지 않는다. base의 채널을 그대로 이어받는다. bounds는 새 위치로 다시
// 구하고 빌드 입력의 bounds 확장은 넣지 않는다. out.warnings는 비운다.
//
// 인자: out은 base와 다른 객체다. 성공하면 통째로 바뀐다. scratch는 임시 배열의 할당기다. null이면
// out의 할당기다.
// 스레드: 서로 다른 out으로 여러 스레드가 함께 불러도 된다. 같은 입력이면 결과가 bit까지 같다.
// 오류: base의 배열 크기나 index가 맞지 않음, 유한하지 않은 값, weldingThreshold가 음수·비유한이면
// InvalidArgument다. 할당 실패는 그 오류다. 실패하면 out은 그대로다.
//
// 사용 예:
//   MeshReductionSettings half;
//   half.percentTriangles = 0.5f;
//   StaticMeshBuildResult lod1(allocator);
//   if (auto reduced = ReduceStaticMeshLod(lod0, half, lod1); !reduced) { return reduced; }
ROCKS_MESHTOOLS_API Result<void> ReduceStaticMeshLod(const StaticMeshBuildResult& base,
                                                     const MeshReductionSettings& settings,
                                                     StaticMeshBuildResult& out,
                                                     Allocator* scratch = nullptr) noexcept;

} // namespace rocks
