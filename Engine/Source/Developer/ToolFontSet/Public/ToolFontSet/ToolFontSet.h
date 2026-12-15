#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/FontFaceData.h>
#include <TextLayout/FontTypes.h>

namespace rocks::ui {

// 조합 글꼴 typeface 안의 face 하나다(UE FTypefaceEntry의 이름·파일·hinting).
struct ToolFontFace {
    StringView typeface;
    // 엔진 폴더 기준 경로다.
    StringView path;
    text::FontHinting hinting = text::FontHinting::Default;
};

// 보조 typeface 하나다(UE FCompositeSubFont — face 목록과 code point 구간).
struct ToolFontSubTypeface {
    Span<const ToolFontFace> faces;
    Span<const text::CodePointRange> ranges;
};

// ToolFontSet이 읽는 파일 구성이다(UE FLegacySlateFontInfoCache::GetDefaultFont 대응 — UI 툴킷
// 49.3절 UV8 시험이 UE 출처 표와 대조한다). 경로는 모두 엔진 폴더 기준이다.
struct ToolFontLayout {
    Span<const ToolFontFace> defaultTypeface;
    Span<const ToolFontFace> fallbackTypeface;
    // UE와 같은 순서다(박스 그리기 등 명시 대체, 아랍 문자, 한글).
    Span<const ToolFontSubTypeface> subTypefaces;
    StringView lastResort;
    StringView icuData;
};

// UI 도구(UI 갤러리·Rocks Strata)의 글꼴 묶음이다(Docs/Design/RocksStrata 16.4절, UI 툴킷 33.4절 —
// 글꼴 파일 고르기는 호출자 몫). 엔진 폴더의 ICU 데이터와 저장소 글꼴(Engine/Source/ThirdParty —
// Roboto 기본 typeface들, DroidSansMono Mono, DroidSansFallback 박스 그리기·블록·전각 보조와
// 대체(CJK 한자·가나 — UI 툴킷 33.14절), Noto Naskh Arabic 아랍 문자, 나눔고딕 한글(Regular·Bold·
// ExtraBold — UE 에디터 한국어 보조와 같은 굵기 배치), 컬러 이모지 마지막 수단)을 읽어 조합 글꼴
// 설정을 만든다. 구성은 `Layout()`이다. backend 생성(TextLayoutBackend — ClientOnly)은 호출자가
// 한다. 엔진 기본 글꼴 에셋(글꼴 설계 FT3)이 생기면 그것으로 바꾼다.
//
// 수명: IcuData는 text::InitializeTextLibraries 계약대로 텍스트 라이브러리를 쓰는 동안(프로세스나
// 그것을 쓰는 모듈이 내려갈 때까지) 살아야 하므로 이 객체는 main 수명이나 모듈 수명이다. Spec은 이
// 객체가 살아 있는 동안 유효하다(FontText::Initialize는 호출 동안만 본다).
//
// 사용 예:
//   ToolFontSet fonts(allocator);
//   if (!fonts.Load()) { return 4; }
//   (void)text::InitializeTextLibraries(fonts.IcuData());
//   auto backend = text::CreateTextBackend({.allocator = &allocator});
//   (void)fontText.Initialize(Move(backend.Value()), fonts.Spec());
class ROCKS_TOOLFONTSET_API ToolFontSet {
public:
    // 기본 typeface 수(Roboto 11 + Mono)다.
    static constexpr usize DefaultTypefaceCount = 12;
    // 보조 typeface 수(명시 대체·아랍·한글)다.
    static constexpr usize SubTypefaceCount = 3;
    // typeface마다의 face 수다(구성 표의 크기와 같은지 ToolFontSet.cpp가 확인한다).
    static constexpr usize FallbackFaceCount = 1;
    static constexpr usize ExplicitFallbackFaceCount = 1;
    static constexpr usize ArabicFaceCount = 1;
    static constexpr usize HangulFaceCount = 10;
    // 모든 typeface의 face 수다.
    static constexpr usize FaceEntryCount = DefaultTypefaceCount + FallbackFaceCount +
                                            ExplicitFallbackFaceCount + ArabicFaceCount +
                                            HangulFaceCount;

    // 읽을 파일 구성이다(정적 표 — 프로세스 수명). Load 전에도 부를 수 있다.
    static const ToolFontLayout& Layout() noexcept;

    explicit ToolFontSet(Allocator& allocator) noexcept;

    ToolFontSet(const ToolFontSet&) = delete;
    ToolFontSet& operator=(const ToolFontSet&) = delete;

    // 엔진 폴더에서 ICU 데이터와 글꼴 파일을 읽어 조합 글꼴 설정을 만든다. 오류: 엔진 폴더·파일이
    // 없으면 NotFound(원인 Error 로그), 글꼴 데이터 오류는 그 오류, 두 번 부르면 Busy.
    Result<void> Load() noexcept;

    Span<const uint8> IcuData() const noexcept {
        return icuData_.View();
    }

    const text::CompositeFontSpec& Spec() const noexcept {
        return spec_;
    }

private:
    Allocator& allocator_;
    Array<uint8> icuData_;
    bool loaded_ = false;
    // Layout 순서(기본, 대체, 보조들)로 이어 둔 face다. Spec의 span이 이 배열을 가리킨다.
    text::CompositeTypefaceEntry faces_[FaceEntryCount];
    text::CompositeSubTypeface subTypefaces_[SubTypefaceCount];
    text::CompositeFontSpec spec_;
};

} // namespace rocks::ui
