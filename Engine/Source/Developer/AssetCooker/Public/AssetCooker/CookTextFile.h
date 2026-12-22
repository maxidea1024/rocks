#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 쿠커가 에셋과 함께 게시할 문구 파일의 입력이다(Docs/Design/Localization 7.6절 "LZ5b2c3 구현
// 규칙"). 내용은 만드는 쪽(asset-cook — LocalizationTools PrepareGameTexts)이 검사한다. 쿠커는
// byte의 형식을 보지 않는다.
namespace rocks {

// 언어 하나의 이진 catalog(`.textcat`)다. 두 칸 모두 빌림이다 — CookProject가 돌아올 때까지 살아
// 있어야 한다.
//
// 사용 예:
//   const CookTextFile files[] = {{"en", source.View()}, {"ko", korean.View()}};
//   request.texts = files;
struct CookTextFile {
    // 정규화한 언어 태그다(원문 언어 "en" 포함). 한 쿠킹에 같은 언어를 두 번 줄 수 없다.
    StringView culture;
    // 파일 내용이다(1 이상 CookedTextMaxBytes 이하).
    Span<const uint8> bytes;
};

} // namespace rocks
