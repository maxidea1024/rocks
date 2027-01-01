#pragma once

#include "FontPageFile.h"

#include <AssetRuntime/BulkData.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

// 미리 구운 글꼴의 페이지 하나다. texture가 null이면 끊긴 페이지이고 나머지 칸은 뜻이 없다.
struct FontPageView {
    ObjectHandle texture{};
    AssetId asset{};
    FontPageShape shape{};
    BulkDataRef pixels{};

    friend bool operator==(const FontPageView&, const FontPageView&) noexcept = default;
};

// 새 화소로 바꿀 페이지 하나다. pixels는 페이지의 형식 그대로다.
struct FontPageUpdate {
    explicit FontPageUpdate(Allocator& allocator) noexcept : pixels(allocator) {
    }

    uint32 page = 0;
    Array<uint8> pixels;
};

// font(Font 에셋)의 페이지를 차례대로 읽는다. 끊겼거나 읽지 못하거나 열리지 않은 페이지는 빈 칸으로
// 남겨 번호가 문자 표와 맞는다. 오류: font의 조회 오류, 할당 실패.
Result<void> ReadFontPages(const TransactionHistory& history, const EditorPackageSet& packages,
                           ObjectHandle font, Array<FontPageView>& out) noexcept;

// 페이지의 지금 원본 화소를 읽는다. 돌려준 것은 scratch나 패키지의 저장소를 가리키며 다음 편집까지
// 산다. 오류: 끊기거나 닫힌 페이지 NotFound, 저장소의 읽기 오류.
Result<Span<const uint8>> ReadFontPagePixels(const EditorPackageSet& packages,
                                             const FontPageView& page,
                                             Array<uint8>& scratch) noexcept;

// 페이지의 원본 화소를 PNG로 path에 쓴다(Docs/Design/Font 17.7절). 저장하지 않은 편집도 지금
// 내용으로 나간다. 오류: 끊긴 페이지 NotFound, 잘못된 경로 InvalidArgument, 읽기·부호화·쓰기의
// 오류.
Result<void> ExportFontPage(Allocator& allocator, const EditorPackageSet& packages,
                            const FontPageView& page, StringView path) noexcept;

// 모두 내보내기의 파일 이름이다("Title_Page_0.png"). 모두 읽기도 이 이름을 찾는다.
Result<String> FontPageFileName(Allocator& allocator, StringView fontName, usize page,
                                StringView extension = "png") noexcept;

// 여러 페이지의 화소를 실행 취소 하나로 바꾼다. updates의 화소는 소비된다. 실패하면 아무것도
// 바뀌지 않는다. 오류: 없거나 끊긴 페이지 NotFound, 화소의 수가 페이지와 다르거나 updates가 비었음
// InvalidArgument, 읽기 전용 PermissionDenied, 다른 편집이 열려 있음 Busy, 기록과 할당의 오류.
//
// 사용 예:
//   Array<FontPageUpdate> updates(allocator);   // DecodeFontPage로 채운다
//   auto done = UpdateFontPages(history, packages, pages.View(), Move(updates));
Result<void> UpdateFontPages(TransactionHistory& history, EditorPackageSet& packages,
                             Span<const FontPageView> pages,
                             Array<FontPageUpdate>&& updates) noexcept;

} // namespace rocks::editor
