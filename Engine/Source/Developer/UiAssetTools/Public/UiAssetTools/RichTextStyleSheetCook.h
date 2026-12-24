#pragma once

#include <AssetCooker/CookProcessor.h>

// RichTextStyleSheet 쿠킹 처리기다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md
// 53.9.2절 7항): 시트 항목을 검사해(RichTextStyleSheet::CreateData — 자료는 버린다) 성공하면
// 기본처럼 에디터 객체 그래프를 쿠킹 패키지로 쓰고, 잘못된 항목이 있으면 쿠킹 실패 진단
// InvalidWidgetAsset(detail = RUI1022 TextStyleSheetInvalid)으로 그 시트를 게시하지 않는다(Error
// 로그). 시트를 쓰는 화면이 없어도 쿠킹에서 드러난다.
//
// 사용 예(제품 처리기 묶음):
//   RichTextStyleSheetCookProcessor sheets;
//   (void)RegisterRichTextStyleSheetCookProcessor(&sheets, table);
namespace rocks {

// 처리기 정체성이다(출력 의미가 바뀌면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId RichTextStyleSheetCookProcessorId{
    Guid{0x5549525453485354ull, 0x0000000000000001ull},
    Guid{0x5549525453485652ull, 0x0000000000000001ull}};

class ROCKS_UIASSETTOOLS_API RichTextStyleSheetCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return RichTextStyleSheetCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;
};

// state(RichTextStyleSheetCookProcessor*)를 RichTextStyleSheet 형식에 등록한다(CookProcessorSetup
// 꼴). 오류: state null InvalidArgument, 표 등록 오류.
ROCKS_UIASSETTOOLS_API Result<void>
RegisterRichTextStyleSheetCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
