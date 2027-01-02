#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <HlodBuildInterface/HlodMeshFacts.h>
#include <HlodBuildInterface/HlodSource.h>
#include <Object/AssetId.h>
#include <Object/InstancedStruct.h>

namespace rocks {

// 빌더 하나가 셀 하나와 층 하나에서 구울 것이다(Docs/Design/Hlod 3.5·4.1절). 빌더가 볼 수 있는 것은
// 이것뿐이고, 다시 구울지 정하는 key는 공통 코드가 여기의 모든 칸에서 만든다. 칸을 더하면 key에도
// 더한다.
//
// 가리키는 것은 Build가 끝날 때까지 산다. 굽는 동안 바뀌지 않아 여러 스레드가 함께 읽는다.
struct HlodBuildInput {
    // 소스다(Actor entity, Component 경로 순).
    Span<const HlodSource> sources{};
    // 소스가 쓰는 메시의 값이다(에셋 id 순, 겹치지 않음).
    Span<const HlodMeshFacts> meshes{};
    // HlodBuilder::ReadSettings가 고른 설정이다.
    const InstancedStruct<>* settings = nullptr;
    // 대신이 보이기 시작하는 거리(cm)다.
    double visibleDistance = 0.0;
    // 소스 전체의 월드 상자(cm)다.
    Box<double> bounds;
};

// input에서 mesh의 값을 찾는다. 없으면 null이다.
ROCKS_HLODBUILDINTERFACE_API const HlodMeshFacts* FindHlodMesh(const HlodBuildInput& input,
                                                               const AssetId& mesh) noexcept;

} // namespace rocks
