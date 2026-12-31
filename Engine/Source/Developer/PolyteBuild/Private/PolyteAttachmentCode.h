#pragma once

#include <PolyteBuild/PolyteEncode.h>

// 붙임 표를 적는다(Docs/Design/Polyte 11.4.1절).
namespace rocks::polyte_build {

// out.attachments의 차례로 붙임마다의 변환과 본의 영향을 적어 out.attachmentWords를 채운다.
// 가중치는 정점과 같은 weightBits bit로 나눠 적으므로, 거친 단계로 합쳐진 정점과 같은 자리로
// 움직인다. 같은 영향은 한 번만 적는다. 오류: 할당 실패.
Result<void> WriteAttachments(const PolyteDag& dag, uint32 weightBits,
                              PolyteEncodedMesh& out) noexcept;

} // namespace rocks::polyte_build
