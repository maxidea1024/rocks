#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Array.h>
#include <TextLayout/FontFileInspector.h>

// 글꼴 파일(ttf·ttc·otf·otc) 임포터다(Docs/Design/Font 14.4절, UE UFontFileImportFactory).
namespace rocks {

// 임포터 이름(`--importer=` 값·기록 importerName)과 버전이다. 결과 byte가 바뀌면 버전을 올린다.
inline constexpr StringView FontFaceImporterName = "font_face";
inline constexpr uint32 FontFaceImporterVersion = 1;

// 새 임포트에서 주 출력 이름 뒤에 붙여 Font의 이름을 만든다(`Roboto` → `Roboto_Font`).
inline constexpr StringView FontCompanionSuffix = "_Font";

// 글꼴 파일을 FontFace로 임포트한다. 파일 byte를 그대로 넣고 하위 face 수를 적는다. 새 임포트면 그
// face를 쓰는 Font도 하나 만든다(FontFaceImportOptions). 만든 Font는 임포트와 묶이지 않으므로
// 재임포트는 FontFace의 원본만 바꾼다.
//
// 사용 예(제품 호스트):
//   FontFaceImporter font;
//   font.SetInspector(&text::InspectFontFile);   // TextLayoutBackend
//   (void)RegisterFontFaceImporter(&font, table, tokens);
class ROCKS_FONTTOOLS_API FontFaceImporter final : public AssetImporter {
public:
    FontFaceImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 하위 face를 열어 보는 함수를 건다. 첫 임포트 전에 부른다. 걸지 않으면 임포트가 Unsupported다.
    // 검사를 빼고 임포트하지 않는다.
    void SetInspector(text::FontFileInspector inspector) noexcept {
        inspector_ = inspector;
    }

    // 파일을 모두 검사한 뒤에 출력을 만들므로 실패한 재임포트는 에셋을 바꾸지 않는다.
    //
    // 오류: 검사 함수 없음 Unsupported, 글꼴이 아니거나 WOFF Unsupported(UnsupportedSourceFormat),
    // 손상·열리지 않는 face CorruptData(InvalidSource, detail = 하위 face 번호), Output·AddBulk·
    // CreateCompanion의 오류, 할당 실패. 경고: 확장자가 내용과 다름 FontExtensionMismatch(detail =
    // text::FontFileKind), 거리장을 만들 수 없는 비트맵 face FontFaceNotScalable(detail = 하위 face
    // 번호), 재임포트에서 face가 줄어듦 FontFaceCountReduced(detail = 새 수).
    Result<void> Import(AssetImportContext& context) noexcept override;

    // 에디터 임포트 창의 칸(Font를 만들지, 하위 face마다 entry를 둘지)과 하위 face 표다. 오류는
    // Import의 검사와 같다. 까닭은 로그에 적는다.
    Result<void> PreviewOptions(const AssetImportSource& source,
                                AssetImportOptionPreview& out) noexcept override;
    Text OptionsHeading() const noexcept override;

private:
    AssetImporterInfo info_;
    text::FontFileInspector inspector_ = nullptr;
};

// state(FontFaceImporter*)를 table에 등록하고 토큰을 tokens에 둔다(AssetImporterSetup 모양). 오류:
// null state InvalidArgument, 등록 오류(FontFace 타입이 등록되지 않았으면 NotFound), 할당 실패.
ROCKS_FONTTOOLS_API Result<void>
RegisterFontFaceImporter(void* state, AssetImporterTable& table,
                         Array<AssetImporterRegistration>& tokens) noexcept;

} // namespace rocks
