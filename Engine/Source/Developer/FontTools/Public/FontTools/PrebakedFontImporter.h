#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Array.h>
#include <TextLayout/FontGlyphBaker.h>

// 미리 구운 글꼴 임포터다(Docs/Design/Font 16장, UE UTrueTypeFontFactory).
namespace rocks {

// 임포터 이름(`--importer=` 값·기록 importerName)과 버전이다. 결과 byte가 바뀌면 버전을 올린다.
inline constexpr StringView PrebakedFontImporterName = "prebaked_font";
inline constexpr uint32 PrebakedFontImporterVersion = 1;

// 구울 문자를 적은 UTF-8 파일의 역할 접두다. 여러 개를 줄 수 있다(예: `characters:ui`).
inline constexpr StringView PrebakedFontCharactersRole = "characters:";

// 글꼴 파일(ttf·ttc·otf·otc)의 글자를 텍스처에 구워 Font를 만든다. 옵션은
// PrebakedFontImportOptions다. 페이지는 `<Font 경로>_Page0`부터의 Texture2D이고 Font가 가리킨다.
// 확장자의 기본 임포터는 FontFaceImporter이므로 이 임포터는 이름으로 고른다.
//
//   asset-import /Game/Fonts/Title Raw/Fonts/Roboto-Bold.ttf --importer=prebaked_font --height=48
//
// 재임포트는 구운 데이터와 페이지의 화소, 화소의 형식을 정하는 설정만 바꾼다. 사용자가 고친 나머지
// 텍스처 설정은 둔다. 있던 Font가 On Demand면 거부한다: 쓰지 않는 자료를 굽게 되기 때문이다. 그런
// 글꼴은 편집기에서 종류를 바꾸며 굽는다(Docs/Design/Font 17.6절).
//
// 사용 예(제품 호스트):
//   PrebakedFontImporter font;
//   font.SetBaker(&text::BakeFontGlyphs);   // TextLayoutBackend
//   (void)RegisterPrebakedFontImporter(&font, table, tokens);
class ROCKS_FONTTOOLS_API PrebakedFontImporter final : public AssetImporter {
public:
    PrebakedFontImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 글자를 굽는 함수를 건다. 첫 임포트 전에 부른다. 걸지 않으면 임포트가 Unsupported다.
    void SetBaker(text::FontGlyphBaker baker) noexcept {
        baker_ = baker;
    }

    // 에셋의 칸은 앞의 모든 일이 성공한 뒤에 쓰므로, 할당 실패가 아니면 실패한 재임포트는 에셋을
    // 바꾸지 않는다. 까닭은 로그에 적는다.
    //
    // 오류: 굽기 함수 없음 Unsupported, 있던 Font가 On Demand임 Unsupported(FontNotPrebaked),
    // 글꼴이 아님 Unsupported(UnsupportedSourceFormat), 손상된
    // 글꼴·UTF-8이 아닌 문자 파일 CorruptData(InvalidSource), 구울 문자가 글꼴에 하나도 없음
    // NotFound(InvalidSource), 옵션이 틀리거나 그 글꼴에 쓸 수 없음 InvalidArgument·Unsupported·
    // CapacityExceeded(InvalidImportOption), 사용자가 취소 Cancelled, Output·AddBulk의 오류, 할당
    // 실패. 경고: 이름을 대고 고른 문자가 글꼴에 없음 FontCharactersMissing(detail = 수).
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
    text::FontGlyphBaker baker_ = nullptr;
};

// state(PrebakedFontImporter*)를 table에 등록하고 토큰을 tokens에 둔다(AssetImporterSetup 모양).
// 오류: null state InvalidArgument, 등록 오류(Font 타입이 등록되지 않았으면 NotFound), 할당 실패.
ROCKS_FONTTOOLS_API Result<void>
RegisterPrebakedFontImporter(void* state, AssetImporterTable& table,
                             Array<AssetImporterRegistration>& tokens) noexcept;

} // namespace rocks
