#pragma once

#include <AssetCooker/CookProcessor.h>

namespace rocks {

inline constexpr NuggetProcessorId FontFaceCookProcessorId{
    Guid{0x524f434b464f4643ull, 0x0000000000000001ull},
    Guid{0x524f434b464f4656ull, 0x0000000000000001ull}};

// FontFace의 쿠킹 처리기다(Docs/Design/Font 14.5절). 에셋과 글꼴 파일을 검사하고, 파일의 byte를
// 그대로 loadingPolicy가 정한 자리에 둔다. Inline은 패키지 안(프로파일 압축), LazyLoad와 Stream은
// 압축하지 않은 sidecar다. 화면이 없는 프로파일(서버)의 패키지에는 파일을 넣지 않는다.
//
// 에디터 객체의 sourceData는 쓰는 동안만 바꾸고, 성공과 실패 모두 되돌린다. byte를 바꾸지 않으므로
// 너겟을 쓰지 않는다. 결과가 달라지게 고치면 버전 Guid를 바꾼다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   FontFaceCookProcessor faceCook;
//   (void)RegisterFontFaceCookProcessor(&faceCook, table);
class ROCKS_FONTTOOLS_API FontFaceCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return FontFaceCookProcessorId;
    }

    // 오류: FontFace가 아님 TypeMismatch, 설정이 틀림이나 파일의 하위 face 수가 subFaceCount와 다름
    // InvalidArgument(InvalidFontAsset — 까닭은 모두 Error 로그), 글꼴 파일이 없음 NotReady, 파일이
    // 글꼴이 아니거나 손상됨 CorruptData(둘 다 InvalidSource), bulk 원본 없음 InvalidArgument, 쓰기
    // 오류, 할당 실패.
    Result<void> Cook(CookContext& context) const noexcept override;
};

// 처리기를 FontFace에 등록한다(state = FontFaceCookProcessor*, table보다 오래 산다). 오류: null
// state InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_FONTTOOLS_API Result<void> RegisterFontFaceCookProcessor(void* state,
                                                               CookProcessorTable& table) noexcept;

} // namespace rocks
