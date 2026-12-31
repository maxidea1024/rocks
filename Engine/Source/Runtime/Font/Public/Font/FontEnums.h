#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 글꼴 에셋의 설정 열거형이다(Docs/Design/Font 4.1절). 값은 UE 5.8과 같고 저장 형식이므로 바꾸지
// 않는다. FontHinting·FontLayoutMethod·FontRasterMode는 TextLayout에 있는 같은 이름의 enum을
// 리플렉션으로 내놓은 것이다. 바꾸는 함수는 FontConversions.h에 있다.
namespace rocks {

// 글자 윤곽을 화소 격자에 맞추는 방식이다(UE EFontHinting).
ROCKS_ENUM()
enum class FontHinting : uint8 {
    Default = 0,
    Auto = 1,
    AutoLight = 2,
    Monochrome = 3,
    None = 4,
};

// 줄 높이를 글꼴이 적은 metric과 경계 상자 중 무엇으로 정하나다(UE EFontLayoutMethod).
ROCKS_ENUM()
enum class FontLayoutMethod : uint8 {
    Metrics = 0,
    BoundingBox = 1,
};

// 글자를 그리는 방식이다(UE EFontRasterizationMode).
ROCKS_ENUM()
enum class FontRasterMode : uint8 {
    Bitmap = 0,
    Msdf = 1,
    Sdf = 2,
    SdfApproximation = 3,
};

// 실행 중에 원본 파일을 올리는 방식이다(UE EFontLoadingPolicy — 4.4절).
ROCKS_ENUM()
enum class FontLoadingPolicy : uint8 {
    // 처음 쓸 때 전체를 읽는다.
    LazyLoad = 0,
    // 필요한 부분만 읽는다. 큰 CJK 글꼴의 메모리를 줄인다.
    Stream = 1,
    // 에셋과 함께 읽는다. 작은 글꼴에 맞는다.
    Inline = 2,
};

// Font 에셋의 종류다(UE EFontCacheType).
ROCKS_ENUM()
enum class FontCacheType : uint8 {
    // 글자를 미리 그려 둔 페이지 텍스처를 쓴다(UE Offline).
    Prebaked = 0,
    // face에서 필요할 때 그린다(UE Runtime).
    OnDemand = 1,
};

// OnDemand 글꼴의 조합을 어디서 얻나다(UE ERuntimeFontSource).
ROCKS_ENUM()
enum class FontRuntimeSource : uint8 {
    // 이 에셋의 compositeFont다.
    Asset = 0,
    // 엔진 기본 조합 글꼴이다(UE CoreStyleDefault).
    DefaultStyle = 1,
};

// 미리 구울 때 고르는 문자 집합이다(UE EFontImportCharacterSet).
ROCKS_ENUM()
enum class FontImportCharacterSet : uint8 {
    Default = 0,
    Ansi = 1,
    Symbol = 2,
};

// 글꼴 파일을 임포트할 때 Font도 만들지다(UE EBatchCreateFontAsset의 Yes·No·CreateIfNoFontExists).
ROCKS_ENUM()
enum class FontCreateMode : uint8 {
    // 만든다. 이름이 찼으면 다음 빈 이름을 쓴다.
    Yes = 0,
    No = 1,
    // 같은 이름의 에셋이 없을 때만 만든다.
    IfMissing = 2,
};

} // namespace rocks
