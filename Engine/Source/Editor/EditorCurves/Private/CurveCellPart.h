#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Text/StringView.h>
#include <Object/RuntimeTypeOps.h>

namespace rocks {

struct TangentCurve;

} // namespace rocks

namespace rocks::editor {

// 커브 원천 struct 안의 곡선 하나다. 곡선 칸은 이것만 보고 원천의 종류를 가리지 않는다
// (Docs/Design/RocksStrata 29.8절 ST6d23).
struct CurveCellPart {
    // 곡선을 담은 멤버의 도구 이름과 형식이다. 벡터 원천은 멤버 하나에 곡선 셋이 있다.
    StringView member;
    TypeId type{};
    // 멤버 값의 주소에서 곡선을 찾는다.
    const TangentCurve& (*read)(const void* value) noexcept = nullptr;
    TangentCurve& (*write)(void* value) noexcept = nullptr;
    // 곡선 이름이다. 비면 속성 이름을 쓴다(곡선이 하나인 원천).
    StringView name;
    LinearColor color{};
};

// 원천 형식 source의 곡선들이다(FloatCurveSource 하나, VectorCurveSource 셋, ColorCurveSource 넷 —
// 순서는 CurveAsset 채널과 같다). 다른 형식이면 비어 있다. 프로그램이 끝날 때까지 유효하다.
//
// 사용 예:
//   for (const CurveCellPart& part : CurveCellParts(handle.Type().type)) { ... }
Span<const CurveCellPart> CurveCellParts(TypeId source) noexcept;

} // namespace rocks::editor
