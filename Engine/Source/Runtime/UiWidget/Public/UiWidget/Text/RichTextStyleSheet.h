#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <UiWidget/Text/RichTextStyleSheetData.h>

namespace rocks::ui {

// 여러 서식 텍스트가 함께 쓰는 스타일 시트 에셋이다(UE URichTextBlock::TextStyleSet이 가리키는
// FRichTextStyleRow 데이터 테이블 — Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md
// 53.9.2절). RichTextBlockWidget::SetStyleSheetAsset이 고르고, WidgetTemplateLibrary가 화면
// 에셋과 함께 읽는다. 이름이 Default인 스타일은 태그 없는 글자의 기본 스타일이다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_UIWIDGET_API RichTextStyleSheet final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit RichTextStyleSheet(Allocator& allocator) noexcept : styles(allocator) {
    }

    // 지금 styles를 위젯이 쓰는 자료로 복사한다. 오류는 RichTextStyleSheetData::TryCreate와 같다.
    //
    // 사용 예(읽어 둔 시트로 바꿈):
    //   auto data = sheet.CreateData(allocator);
    //   if (data) { (void)widget->SetStyleSheet(data.Value()); }
    Result<SharedPtr<const RichTextStyleSheetData>>
    CreateData(Allocator& allocator) const noexcept {
        return RichTextStyleSheetData::TryCreate(styles.View(), allocator);
    }

    ROCKS_PROPERTY(Edit, Category = "Styles", ElementTitle = "name",
                   Help = "Named styles shared by rich text. The style named Default applies to "
                          "text outside any tag.")
    Array<RichTextStyle> styles;
};

} // namespace rocks::ui
