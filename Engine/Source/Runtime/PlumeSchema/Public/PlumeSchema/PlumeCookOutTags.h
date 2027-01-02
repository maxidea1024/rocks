#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 렌더러 쿠킹 제외의 저장 태그 키다(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md
// 10.19.4.2절). 시스템 저장 태그 hook(PlumeSchema)이 내고 시스템 쿠킹 처리기(PlumeCook)의
// ClassifyCookDependency가 읽는다.
// - PlumeCookOutDisabled: enabled가 거짓인 렌더러만 참조하는 Hard 의존 id(키 하나에 id마다 값
//   하나 — AssetTagSink::AddAsset).
// - PlumeCookOutStatic: 위 렌더러와 resolvedStaticEnabled가 거짓인 렌더러만 참조하는 Hard 의존 id.
// - PlumeCookOutVersion: hook이 판정을 남겼다는 표지(값 PlumeCookOutVersionValue — 집합이 비어도
//   늘 낸다). 표지가 없는 옛 에셋은 처리기가 렌더러를 빼지 않는다. 값은 판이다 — 1: 렌더러 제외와
//   Sprite static bool 레시피(PU6d), 2: Ribbon static bool 레시피까지(PU7e5a — Docs/Design/Plume/
//   10-Renderers/10.21-Pu7eRenderConnection.ko.md 10.21.6절). 처리기는 판 1 저장본의 Ribbon
//   static bool을 바꾸지 않는다(선언이 없다 — Warning 뒤 다시 저장하라고 알림).
namespace rocks {

inline constexpr StringView PlumeCookOutDisabledTagKey = "PlumeCookOutDisabled";
inline constexpr StringView PlumeCookOutStaticTagKey = "PlumeCookOutStatic";
inline constexpr StringView PlumeCookOutVersionTagKey = "PlumeCookOutVersion";
inline constexpr StringView PlumeCookOutVersionValue = "2";
// Ribbon static bool 레시피를 선언한 첫 표지 판이다.
inline constexpr uint32 PlumeCookOutRibbonRecipeVersion = 2;

// 표지 값의 판이다("1"·"2"). 모르는 값은 0이다(표지 없음과 같다 — 새 엔진이 쓴 판을 옛 처리기가
// 짐작하지 않는다).
inline uint32 PlumeCookOutTagVersion(StringView value) noexcept {
    if (value == "1") {
        return 1;
    }

    return value == "2" ? 2 : 0;
}

} // namespace rocks
