#pragma once

#include <Core/Containers/Array.h>
#include <UiWindowHost/Text/FontText.h>

// 데모가 쓰는 글꼴 묶음이다(Docs/Design/UiToolkit 33.4절 — 글꼴 파일 고르기는 호출자 몫). ICU
// 데이터를 읽어 글꼴 라이브러리를 초기화하고, TextLayoutBackend(FreeType·HarfBuzz·ICU)와 저장소
// 시험 글꼴(Roboto 기본, 나눔고딕 한글, Noto Naskh Arabic 아랍 문자, 컬러 이모지 마지막 fallback)의
// 조합 글꼴로 FontText를 준비한다. ICU 데이터는 프로세스 끝까지 살아야 하므로 이 객체는 main
// 수명이다.
//
// 사용 예:
//   DemoFonts fonts(allocator);
//   FontText text(allocator, renderer);
//   if (!fonts.Initialize(text)) { ... }
namespace rocks::ui {

class DemoFonts {
public:
    explicit DemoFonts(Allocator& allocator) noexcept;
    DemoFonts(const DemoFonts&) = delete;
    DemoFonts& operator=(const DemoFonts&) = delete;

    // 엔진 폴더·ICU 데이터·글꼴 파일을 찾지 못하면 NotFound, 글꼴 오류는 그 오류다.
    Result<void> Initialize(FontText& text) noexcept;

private:
    Allocator& allocator_;
    Array<uint8> icuData_;
};

} // namespace rocks::ui
