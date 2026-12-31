#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 보통 메시를 가상 그림자의 풀에 그리는 GPU self-test(Docs/Design/VirtualShadows 5.5·7.2절, Sandbox
// --renderer-self-test)다. 구 여럿을 점광원, spot, 방향광의 페이지에 그린다.
// - 풀의 깊이가 구의 식과 같다. 거울로 뒤집힌 물체, 방향광의 가까운 면보다 앞인 물체, 그리기 거리
//   밖인 인스턴스 묶음, 메시가 아직 없는 그리기가 들어 있다.
// - GPU가 만든 간접 인자와 인스턴스 목록이 CPU 기준(Renderer/VirtualShadowMeshReference.h)과 같다.
// - 그린 풀에서 그림자를 한 번 읽은 답이 구의 식과 같다(VirtualShadowTestReads).
// - 목록의 용량을 넘은 프레임에도 용량 안의 항목만 적고, 몇 프레임 뒤에 용량이 넉넉해진다.
// 정적 메시만 그린다. 스킨·스플라인 메시와 머티리얼 셰이더는 렌더러 장면 시험이 본다. 가상 그림자를
// 쓰지 않는 장치에서는 돌지 않는다. 실패 수를 돌려준다.
rocks::uint32 RunVirtualShadowMeshChecks(const char* name, rocks::graphics::Device& device,
                                         rocks::Allocator& allocator) noexcept;

} // namespace sandbox
