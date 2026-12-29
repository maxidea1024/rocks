#pragma once

#include <AssetCooker/CookProcessor.h>

// 글꼴 쿠킹 처리기 둘이 함께 쓰는 것이다(Docs/Design/Font 14.5절).
namespace rocks::font_cook {

// 실패 진단을 채우고 error를 돌려준다. 할당 실패의 진단 코드는 늘 None이다.
Result<void> Fail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                  uint64 detail = 0) noexcept;

// 쿠킹하는 패키지의 대표 에셋이다. 타입이 type이 아니면 TypeMismatch다. 실패의 진단까지 남긴다.
Result<ObjectHandle> FindAsset(const CookContext& context, TypeId type) noexcept;

// 로그에 적는 에셋 경로다.
StringView AssetPath(const CookContext& context) noexcept;

} // namespace rocks::font_cook
