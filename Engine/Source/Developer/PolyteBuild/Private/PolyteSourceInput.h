#pragma once

#include <PolyteBuild/PolyteDag.h>

// 밖에서 받은 정점 배열을 검사하고 정점마다 이어 놓는다(Docs/Design/Polyte 2.2절).
namespace rocks::polyte_build {

// 배열의 크기, 번호, 값이 맞는지다. tangents가 거짓이면 tangent는 보지 않는다.
bool ValidSource(const PolyteSourceVertices& source, Span<const uint32> indices,
                 Span<const uint16> triangleSections, bool tangents) noexcept;

PolyteVertexFormat ChooseSourceFormat(const PolyteSourceVertices& source, bool tangents) noexcept;

// 속성을 정점마다 이어진 배열로 바꿔 out 끝에 더한다. format이 메시보다 넓으면 없는 색은 흰색이고
// 없는 UV와 본의 영향은 0이다. tangent는 메시에 있어야 한다. 오류: 할당 실패.
Result<void> GatherAttributes(const PolyteSourceVertices& source, const PolyteVertexFormat& format,
                              Array<float>& out) noexcept;

} // namespace rocks::polyte_build
