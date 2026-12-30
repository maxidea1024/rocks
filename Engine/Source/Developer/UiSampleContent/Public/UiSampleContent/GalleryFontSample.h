#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class ObjectRegistry;
} // namespace rocks

// UiDemo 갤러리의 글꼴 견본이다(Docs/Design/Font 14.7절). FontFace 셋과 그것을 조합한 Font
// 하나이고, ui-gallery-content 명령이 쓴다. 갤러리 Text 탭의 "FONT ASSET" 묶음이 이 Font로 글을
// 그린다.
//
// 라틴은 좁은 굵은 기울임, 한글은 굵기가 달라 기본 UI 글꼴과 눈으로 구별된다. 로딩 방식은 셋이 서로
// 다르다(쿠킹한 세 배치를 한 화면에서 본다).
namespace rocks::ui {

// FontFace 하나다. 원본은 저장소의 시험 글꼴 파일이고 복사하지 않는다.
struct GalleryFontFace {
    StringView path;
    AssetId id;
    // 엔진 디렉터리에서 원본까지다.
    StringView sourceFile;
    // FontFace::loadingPolicy의 열거자 이름이다.
    StringView loadingPolicy;
};

// BuildGalleryFont가 받는 face의 순서다(GalleryFontFaces와 같다).
enum class GalleryFontScript : uint32 {
    Latin,
    Hangul,
    Arabic,
    Count
};

// 아랍 구간이 쓰는 하위 face다(원본 collection의 두 번째).
inline constexpr int32 GalleryArabicSubFace = 1;

inline constexpr StringView GalleryFontPath = "/Game/Fonts/GalleryFont";
inline constexpr AssetId GalleryFontAssetId{Guid{0x0b70a0015c3e4d21ull, 0x9f6a0000000000a7ull}};

// 임포트할 FontFace 셋이다(GalleryFontScript 순).
ROCKS_UISAMPLECONTENT_API Span<const GalleryFontFace> GalleryFontFaces() noexcept;

// font(열린 새 Font)에 조합 글꼴을 짓는다: 기본 typeface는 Latin, 보조 typeface 둘이 한글과 아랍
// 구간이다. faces는 GalleryFontScript 순의 FontFace handle이다. 오류: faces의 수가 다르거나 빈
// handle InvalidArgument, 이름 pool 없는 Registry NotReady, 할당·객체 생성 실패.
//
// 사용 예:
//   auto built = BuildGalleryFont(objects, font, faces);
ROCKS_UISAMPLECONTENT_API Result<void> BuildGalleryFont(ObjectRegistry& objects, ObjectHandle font,
                                                        Span<const ObjectHandle> faces) noexcept;

} // namespace rocks::ui
