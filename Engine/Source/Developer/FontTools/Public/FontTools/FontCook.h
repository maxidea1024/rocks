#pragma once

#include <AssetCooker/CookProcessor.h>

namespace rocks {

inline constexpr NuggetProcessorId FontCookProcessorId{
    Guid{0x524f434b464f4e43ull, 0x0000000000000001ull},
    Guid{0x524f434b464f4e56ull, 0x0000000000000001ull}};

// Font의 쿠킹 처리기다(Docs/Design/Font 14.5절). 실행이 거부할 글꼴을 쿠킹에서 막는다. 값은 그대로
// 쓴다. 참조한 FontFace의 하위 face 번호는 그 subFaceCount로 검사하므로 글꼴 파일은 읽지 않는다.
// 미리 구운 페이지는 텍스처 처리기가 쿠킹한다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   FontCookProcessor fontCook;
//   (void)RegisterFontCookProcessor(&fontCook, table);
class ROCKS_FONTTOOLS_API FontCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return FontCookProcessorId;
    }

    // 오류: Font가 아님 TypeMismatch, ValidateFont의 잘못이 있음 InvalidArgument(InvalidFontAsset,
    // detail = 첫 잘못의 FontIssue::Kind — 모두 Error 로그), 쓰기 오류, 할당 실패. 하위 face 수를
    // 모르는 것(SubFaceCountUnknown)도 쿠킹에서는 잘못이다. 페이지의 화소가 구운 뒤에 바뀐 것
    // (PageContentChanged)은 Warning 로그만 남긴다.
    Result<void> Cook(CookContext& context) const noexcept override;
};

// 처리기를 Font에 등록한다(state = FontCookProcessor*, table보다 오래 산다). 오류: null state
// InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_FONTTOOLS_API Result<void> RegisterFontCookProcessor(void* state,
                                                           CookProcessorTable& table) noexcept;

} // namespace rocks
