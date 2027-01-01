#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Font/FontFaceIssue.h>
#include <Font/FontIssue.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

// 글꼴 에셋의 검사다(Docs/Design/Font 4.3.1절). 편집기, 쿠킹, 실행이 같은 규칙을 쓴다. 저장은 막지
// 않는다. 채우는 중인 글꼴도 저장할 수 있어야 한다.
//
// 사용 예:
//   Array<FontIssue> issues(allocator);
//   if (auto checked = ValidateFont(registry, access, font, issues); !checked) { return checked; }
//   for (const FontIssue& issue : issues) {
//       if (IsFontError(issue.kind)) { ... DescribeFontIssue(issue.kind) ... }
//   }
//
// 스레드: registry의 소유 스레드 전용이다.
namespace rocks {

class ObjectRegistry;

// Font::defaultSize가 들어야 하는 범위다(FontIssue::Kind::DefaultSizeOutOfRange).
inline constexpr int32 MinDefaultFontSize = 1;
inline constexpr int32 MaxDefaultFontSize = 1000;

// Font 에셋 font의 잘못을 모두 out 끝에 더한다. 잘못이 있어도 끝까지 본다. 지금 종류(cacheType·
// runtimeSource)가 쓰는 칸만 본다. face 자신의 잘못은 보지 않는다(ValidateFontFace). 오류: font를
// 읽지 못함(없거나 다른 타입), 할당 실패. 잘못을 찾은 것은 오류가 아니다.
ROCKS_FONT_API Result<void> ValidateFont(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, ObjectHandle font,
                                         Array<FontIssue>& out) noexcept;

// FontFace 에셋 face의 잘못을 모두 out 끝에 더한다. 원본 파일은 보지 않는다. 오류는 ValidateFont와
// 같다.
ROCKS_FONT_API Result<void> ValidateFontFace(ObjectRegistry& registry,
                                             const ObjectAccessContext& access, ObjectHandle face,
                                             Array<FontFaceIssue>& out) noexcept;

} // namespace rocks
