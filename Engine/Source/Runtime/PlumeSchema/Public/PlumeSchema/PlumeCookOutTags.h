#pragma once

#include <Core/Text/StringView.h>

// 렌더러 쿠킹 제외의 저장 태그 키다(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md
// 10.19.4.2절). 시스템 저장 태그 hook(PlumeSchema)이 내고 시스템 쿠킹 처리기(PlumeCook)의
// ClassifyCookDependency가 읽는다.
// - PlumeCookOutDisabled: enabled가 거짓인 렌더러만 참조하는 Hard 의존 id(키 하나에 id마다 값
//   하나 — AssetTagSink::AddAsset).
// - PlumeCookOutStatic: 위 렌더러와 resolvedStaticEnabled가 거짓인 렌더러만 참조하는 Hard 의존 id.
// - PlumeCookOutVersion: hook이 판정을 남겼다는 표지(값 PlumeCookOutVersionValue — 집합이 비어도
//   늘 낸다). 표지가 없는 옛 에셋은 처리기가 렌더러를 빼지 않는다.
namespace rocks {

inline constexpr StringView PlumeCookOutDisabledTagKey = "PlumeCookOutDisabled";
inline constexpr StringView PlumeCookOutStaticTagKey = "PlumeCookOutStatic";
inline constexpr StringView PlumeCookOutVersionTagKey = "PlumeCookOutVersion";
inline constexpr StringView PlumeCookOutVersionValue = "1";

} // namespace rocks
