#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/FontFaceData.h>

namespace rocks::ui {

// UI 도구(UI 갤러리·Rocks Strata)의 글꼴 묶음이다(Docs/Design/RocksStrata 16.4절, UI 툴킷 33.4절 —
// 글꼴 파일 고르기는 호출자 몫). 엔진 폴더의 ICU 데이터와 저장소 글꼴(Engine/Source/ThirdParty —
// Roboto 기본 typeface들, DroidSansMono Mono, 나눔고딕 한글, Noto Naskh Arabic 아랍 문자,
// DroidSansFallback 박스 그리기·블록·전각 보조와 대체(CJK 한자·가나 — UI 툴킷 33.14절), 컬러 이모지
// 마지막 수단)을 읽어 조합 글꼴 설정을 만든다. backend 생성(TextLayoutBackend —
// ClientOnly)은 호출자가 한다. 엔진 기본 글꼴 에셋(글꼴 설계 FT3)이 생기면 그것으로 바꾼다.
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
    text::CompositeTypefaceEntry defaultFaces_[DefaultTypefaceCount];
    text::CompositeTypefaceEntry hangulFace_[1];
    text::CompositeTypefaceEntry arabicFace_[1];
    text::CompositeTypefaceEntry fallbackFace_[1];
    text::CompositeSubTypeface subTypefaces_[3];
    text::CompositeFontSpec spec_;
};

} // namespace rocks::ui
