#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <TextLayout/CompositeFont.h>

namespace rocks {

// Font 에셋에서 뽑은 실행용 조합 기술이다(Docs/Design/Font 13.6절). FontAssetProvider::Resolve가
// 만든다. 이름, 구간, 언어, 글꼴 자료를 모두 소유하므로 에셋이 내려가도 쓸 수 있다.
//
// 사용 예:
//   auto spec = provider.Resolve(lease);
//   if (!spec) { return spec.Error(); }
//   if (spec.Value()->UsesHostDefault()) { ... 호스트의 기본 글꼴을 쓴다 ... }
//   auto font = text::ResolvedCompositeFont::TryCreate(allocator, faces,
//                                                      spec.Value()->Composite());
//
// 스레드: 글꼴 자료를 만든 스레드에서 부순다(FontFaceData).
class ROCKS_FONT_API ResolvedFontSpec {
public:
    explicit ResolvedFontSpec(Allocator& allocator) noexcept
        : strings_(allocator), entries_(allocator), ranges_(allocator), cultures_(allocator),
          subTypefaces_(allocator) {
    }

    ResolvedFontSpec(const ResolvedFontSpec&) = delete;
    ResolvedFontSpec& operator=(const ResolvedFontSpec&) = delete;

    // Font의 runtimeSource가 DefaultStyle인지다. 참이면 Composite가 비어 있다.
    bool UsesHostDefault() const noexcept {
        return usesHostDefault_;
    }

    // 조합 기술이다. 안의 Span과 이름은 이 객체가 사는 동안 유효하다.
    const text::CompositeFontSpec& Composite() const noexcept {
        return composite_;
    }

private:
    friend class FontSpecBuilder;

    // 이름과 언어의 글이다. 아래 배열이 가리키므로 미리 잡은 자리에만 더한다.
    Array<String> strings_;
    Array<text::CompositeTypefaceEntry> entries_;
    Array<text::CodePointRange> ranges_;
    Array<StringView> cultures_;
    Array<text::CompositeSubTypeface> subTypefaces_;
    text::CompositeFontSpec composite_{};
    bool usesHostDefault_ = false;
};

} // namespace rocks
