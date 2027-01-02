#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowMeshDraws.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

// GPU가 읽는 것과 같은 값이다.
struct VirtualShadowMeshReferenceInputs {
    VirtualShadowMeshDrawView draws;
    // draws에 준 화면 카메라의 위치(cm)다.
    Vec3d camera;
    Span<const VirtualShadowMap> maps;
    // 페이지 관리가 끝난 뒤의 페이지 표와 플래그 버퍼다.
    Span<const uint32> table;
    Span<const uint32> flags;
    // GPU Scene(행마다 GpuSceneInstanceFloat4Count개)과 인스턴스 묶음의 값이다. 묶음이 없으면 뒤의
    // 것은 비어도 된다.
    Span<const shader::ShaderFloat4> scene;
    Span<const shader::ShaderFloat4> instanceGroups;
    // 상자의 모서리(그 mip의 texel)와 거리·크기의 상대 차이가 이 안이면 어느 쪽이든 맞는 것으로
    // 본다.
    double texelTolerance = 1.0 / 16.0;
    double relativeTolerance = 1.0e-5;
};

// 구간을 편 인스턴스 하나와 광원 하나의 짝이다. 셰이더의 MeshCandidate와 같다.
struct VirtualShadowMeshCandidate {
    // GPU Scene 행 | 갈래의 플래그다.
    uint32 row = 0;
    // VirtualShadowMeshDraws::Lights의 번호다.
    uint32 light = 0;
    // 그 광원의 맵 가운데 닿는 것의 bit다.
    uint32 maps = 0;
    // 이 인스턴스가 드는 그리기의 번호가 DrawLists의 어디에 몇 개 있는가다.
    uint32 firstDraw = 0;
    uint32 drawCount = 0;
};

// 그릴 항목 하나다.
struct VirtualShadowMeshReferenceItem {
    // 그리기 번호 × 3 + 창 크기다.
    uint32 slot = 0;
    // GPU Scene 행이다.
    uint32 row = 0;
    // 창의 word 둘(Shared/VirtualShadowMeshLayout.h)이다.
    uint32 window = 0;
    uint32 map = 0;
    // 거짓이면 계산 오차로 갈리는 항목이다. GPU의 목록에 있어도, 없어도 맞다.
    bool certain = false;

    bool operator==(const VirtualShadowMeshReferenceItem&) const noexcept = default;
};

// draws의 묶음을 셰이더(Scene/InstanceRuns.rsh)와 같은 배치로 읽어 인스턴스마다 후보 하나로 펴서
// out 끝에 더한다. 시험에만 쓴다. 오류: 묶음이 배치의 약속을 어기면 CorruptData(첫 구간이 이어지지
// 않음, 앞선 수가 틀림, 마지막이 아닌데 덜 참, 번호가 범위 밖), 할당 실패.
ROCKS_RENDERER_API Result<void>
ExpandVirtualShadowMeshRuns(const VirtualShadowMeshDrawView& draws,
                            Array<VirtualShadowMeshCandidate>& out) noexcept;

// 보통 메시를 페이지에 나눠 놓는 CS들(VirtualShadowMeshGpu)의 CPU 기준 구현이다
// (Docs/Design/VirtualShadows 5.5·7.2절). 배정밀도로 셈하고 페이지를 하나씩 본다. 시험에만 쓴다.
// 결과는 out 끝에 (slot, row, window, map)의 차례로 정렬해 더한다. 오류:
// ExpandVirtualShadowMeshRuns의 것, 할당 실패.
//
// 사용 예:
//   Array<VirtualShadowMeshReferenceItem> expected(allocator);
//   auto built = BuildVirtualShadowMeshReference(inputs, expected);
ROCKS_RENDERER_API Result<void>
BuildVirtualShadowMeshReference(const VirtualShadowMeshReferenceInputs& inputs,
                                Array<VirtualShadowMeshReferenceItem>& out) noexcept;

} // namespace rocks::render
