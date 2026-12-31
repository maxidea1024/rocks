#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

// 삼각형 수를 줄이는 축소기다(Docs/Design/Polyte 2.2절).
namespace rocks {

// 정점 하나의 최대 속성 수다(라이브러리 상한).
inline constexpr uint32 MeshSimplifyMaxAttributes = 32;

// 정점마다의 표시(bit)다.
// 움직이지도 없애지도 않는다. 위치와 속성이 bit까지 그대로 남는다.
inline constexpr uint8 MeshSimplifyVertexLocked = 1u << 0;
// CrossSeams에서도 이 정점의 속성 경계를 넘지 않는다(머티리얼 경계).
inline constexpr uint8 MeshSimplifyVertexKeepSeam = 1u << 1;

// 얼마나 자유롭게 줄이는가다. 뒤로 갈수록 더 줄지만 모양이 나빠진다.
enum class MeshSimplifyMode : uint8 {
    // 위상과 속성 경계(같은 위치에 정점이 여럿인 곳)를 지킨다.
    KeepSeams,
    // 속성 경계를 넘어 줄인다. KeepSeam 정점의 경계만 지킨다.
    CrossSeams,
    // 위상을 보지 않는다. 떨어진 조각이 붙을 수 있다. 위치와 속성은 새 값을 만들지 않고 원래 정점만
    // 고른다.
    IgnoreTopology
};

// SimplifyMesh의 입력이다. 배열은 제자리에서 바뀐다.
struct MeshSimplifyInput {
    // 정점 위치(cm)다. 축소는 남은 정점을 가장 알맞은 자리로 옮긴다.
    Span<Vec3> positions;
    // 정점마다 attributeWeights.Size()개의 값이다(정점 0의 모든 값, 정점 1의 모든 값, …). 값이
    // attributeStride개마다 놓였으면 그 뒤의 것은 보지도 바꾸지도 않는다. 남은
    // 정점의 값도 새로 구한다. 가중치가 0인 값은 바뀌지 않는다. 단위 벡터는 길이가 달라질 수 있으니
    // 호출자가 다시 정규화한다.
    Span<float> attributes;
    // 속성 값이 1만큼 틀린 것을 그 부분의 크기(접힌 삼각형 넓이의 제곱근)의 몇 배만큼 위치가 틀린
    // 것과 같게 볼지다. 예: 가중치가 1이고 크기가 20 cm인 부분의 법선이 0.1만큼 틀리면 2 cm
    // 틀린 것이다. 그래서 메시 크기를 바꿔도 가중치는 그대로 쓴다. 음수일 수 없다.
    Span<const float> attributeWeights;
    // 정점과 다음 정점 사이의 float 수다. 0이면 attributeWeights.Size()다. 축소와 관계없는 값(본의
    // 영향 따위)을 정점마다 함께 둘 때 쓴다: 남은 정점은 자기 것을 그대로 가진다.
    uint32 attributeStride = 0;
    // 정점마다의 표시다. 비어 있으면 모두 0이다. 위치가 같은 정점은 하나만 잠가도 함께 잠긴다.
    Span<const uint8> vertexFlags;
    // 삼각형 목록이다. 앞에서부터 줄인 결과를 쓴다. 정점은 지우지 않으므로 쓰이지 않는 정점이
    // 남는다(BuildVertexFetchOrder로 당긴다). 떨어진 조각의 차례는 그대로다. 크기가 비슷한 조각은
    // 목록의 앞뒤를 가리지 않고 고르게 없앤다.
    Span<uint32> indices;
    // 이 수까지 줄인다. 위상이나 maxError 때문에 더 많이 남을 수 있다.
    uint32 targetTriangles = 0;
    // 이 오차(cm)를 넘으면 멈춘다.
    float maxError = NumericLimits<float>::Max();
    MeshSimplifyMode mode = MeshSimplifyMode::KeepSeams;
    // 열린 경계(삼각형 하나만 쓰는 모서리)의 정점을 모두 잠근다.
    bool lockBorders = false;
    // 목표에 못 미치면 떨어져 있는 작은 조각(잎사귀 카드 따위)을 통째로 없앤다. 조각이 작을수록
    // 먼저 없어진다. 거짓이면 모서리를 접어서만 줄이므로 정점이 잠겼거나 경계로만 된 조각은 남는다.
    // IgnoreTopology는 이 값을 보지 않는다.
    bool removeSmallParts = false;
    // removeSmallParts가 가장 큰 조각까지 없애지 않게 한다. 접어서 더 줄지 않는 메시는 조각을
    // 없애도 목표에 이르지 못해 모두 없어질 수 있다(열린 경계를 잠근 카드 따위). 참이면
    // 그때 처음 메시에서 접기만 다시 하고, 가장 큰 조각을 남기는 만큼만 조각을 없앤다. 목표보다
    // 많이 남을 수 있다. 다른 경우의 결과는 거짓일 때와 bit까지 같다. targetTriangles가 0이면 보지
    // 않는다.
    //
    // 예: 메시의 거친 LOD처럼 비어 있으면 안 되는 결과를 만들 때 켠다.
    bool keepLargestPart = false;
};

struct MeshSimplifyResult {
    // indices 앞부분에 남은 삼각형 수다. 0일 수 있다(모두 한 점으로 줄어든 메시).
    uint32 triangleCount = 0;
    // 축소가 만든 가장 큰 오차(cm)다. 속성 오차도 가중치만큼 든다. 다만 접힌 조각의 크기를 넘지
    // 않는다: 속성이 아무리 달라도 틀린 부분은 그 조각뿐이다. 평면만 줄여도 0은 아니다:
    // 삼각형 모양을 고르게 하려고 옮긴 거리의 0.0003배쯤이 든다.
    float error = 0.0f;
};

// 메시의 삼각형 수를 targetTriangles까지 줄인다. 같은 입력이면 결과가 bit까지 같다.
//
// 스레드: 여러 스레드가 서로 다른 입력으로 함께 불러도 된다.
// 오류: 배열 크기가 맞지 않음, 유한하지 않은 위치·속성, 정점 수를 넘는 index, 음수이거나 유한하지
// 않은 가중치, 속성 수가 MeshSimplifyMaxAttributes보다 많음, maxError가 음수나 NaN이면
// InvalidArgument다. 이때 입력은 바뀌지 않는다. 라이브러리의 임시 메모리가 모자라면 Fatal이다.
//
// 사용 예:
//   const float weights[] = {1.0f, 1.0f, 1.0f};   // 법선
//   MeshSimplifyInput input;
//   input.positions = positions.View();
//   input.attributes = normals.View();
//   input.attributeWeights = weights;
//   input.indices = indices.View();
//   input.targetTriangles = triangles / 2;
//   auto reduced = SimplifyMesh(input);
//   if (!reduced) { return reduced.Error(); }
//   indices.TryResize(reduced.Value().triangleCount * 3);
ROCKS_MESHREDUCTION_API Result<MeshSimplifyResult>
SimplifyMesh(const MeshSimplifyInput& input) noexcept;

} // namespace rocks
