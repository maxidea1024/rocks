#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

class DynamicMesh;
struct MeshCornerTangents;

// 접선 층(MeshAttributes::Tangents)을 UV와 법선에서 다시 만든다(UE
// TMeshTangents::ComputeDefaultOverlayTangents — Docs/Design/DynamicMesh 5.6절). 노멀 맵을 쓰는
// 머티리얼에 필요하다. xyz는 U가 커지는 방향이고 법선에 수직이다. 쌍법선은 Cross(법선, xyz) * w다.
//
// 한 정점에서 UV와 법선의 원소가 모두 같고 쌍법선의 부호도 같은 삼각형끼리 원소 하나를 나눠 쓴다.
// 그래서 접선의 이음매는 UV와 법선의 이음매를 합친 것에, 거울처럼 뒤집힌 UV가 만나는 자리를 더한
// 것이다.
//
// - UV가 한 점이나 선으로 눌린 삼각형과 넓이가 없는 삼각형은 이웃의 원소를 함께 쓰고, 그럴 이웃이
//   없으면 법선에 수직인 아무 방향이다.
// - 법선이 없거나 길이가 0인 코너는 면의 법선을 쓰고 이웃 삼각형과 나눠 쓰지 않는다.
// - UV가 없는 삼각형에는 접선도 없다.
//
// 접선 층이 없으면 켠다. 법선이나 UV를 고친 뒤에는 다시 부른다. 오류: uvLayer나 법선 층이 없으면
// InvalidArgument, 그 밖은 allocator 오류다(접선 층의 내용은 그대로다).
//
// 사용 예:
//   if (auto computed = ComputeNormalsByAngle(mesh, 40.0); !computed) { return computed; }
//   if (auto computed = ComputeTangents(mesh); !computed) { return computed; }
ROCKS_DYNAMICMESH_API Result<void> ComputeTangents(DynamicMesh& mesh, uint32 uvLayer = 0) noexcept;

// 같은 접선을 메시에 넣지 않고 tangents에 준다. 메시를 고치지 않고 그릴 때 쓴다. 법선 층이 없으면
// 모든 삼각형이 면의 법선을 쓴다. tangents의 앞 내용은 지운다. 오류: uvLayer가 없으면
// InvalidArgument, 그 밖은 allocator 오류다(tangents는 비었다).
ROCKS_DYNAMICMESH_API Result<void> ComputeCornerTangents(const DynamicMesh& mesh, uint32 uvLayer,
                                                         MeshCornerTangents& tangents) noexcept;

} // namespace rocks
