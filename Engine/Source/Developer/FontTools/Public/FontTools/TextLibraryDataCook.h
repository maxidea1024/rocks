#pragma once

#include <AssetCooker/CookProcessor.h>

namespace rocks {

inline constexpr NuggetProcessorId TextLibraryDataCookProcessorId{
    Guid{0x524f434b544c4443ull, 0x0000000000000001ull},
    Guid{0x524f434b544c4456ull, 0x0000000000000001ull}};

// TextLibraryData의 쿠킹 처리기다(Docs/Design/Font 15.3절). 자료를 그대로 패키지 안에 둔다. 시작할
// 때 통째로 읽으므로 sidecar로 나누지 않는다. 화면이 없는 프로파일(서버)의 패키지에는 넣지 않는다.
//
// 자료의 판이 링크한 ICU와 맞는지는 보지 않는다. 실행이 등록하기 전에 확인한다(15.4절). 에디터
// 객체의 data는 쓰는 동안만 바꾸고, 성공과 실패 모두 되돌린다. 결과가 달라지게 고치면 버전 Guid를
// 바꾼다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   TextLibraryDataCookProcessor dataCook;
//   (void)RegisterTextLibraryDataCookProcessor(&dataCook, table);
class ROCKS_FONTTOOLS_API TextLibraryDataCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return TextLibraryDataCookProcessorId;
    }

    // 오류: TextLibraryData가 아님 TypeMismatch, 자료가 없음 NotReady와 손상됨 CorruptData(둘 다
    // InvalidSource), bulk 원본 없음 InvalidArgument, 쓰기 오류, 할당 실패.
    Result<void> Cook(CookContext& context) const noexcept override;
};

// 처리기를 TextLibraryData에 등록한다(state = TextLibraryDataCookProcessor*, table보다 오래 산다).
// 오류: null state InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_FONTTOOLS_API Result<void>
RegisterTextLibraryDataCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
