#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/SoftObjectRef.h>
#include <UiCore/Styles/FontStyle.h>

namespace rocks::ui {

// 위젯과 서식 스타일이 저장하는 글꼴이다(UE FSlateFontInfo의 글꼴·typeface·자간·기울임 —
// Docs/Design/UiToolkit/53-Ut6Completion/53.21-FontAssets.ko.md 53.21.7절). 크기는 위젯의
// fontSize가 정한다. 기본값은 호스트 기본 글꼴의 Regular다.
//
// 사용 예:
//   WidgetFont font(allocator);
//   (void)font.asset.TryAssign(titleFontAsset, {});   // Font 에셋 id
//   (void)font.typeface.TryAssign("Bold");
//   (void)label->SetFont(font);
ROCKS_STRUCT()
struct ROCKS_UIWIDGET_API WidgetFont {
    ROCKS_GENERATED_BODY()

    explicit WidgetFont(Allocator& allocator) noexcept : asset(allocator), typeface(allocator) {
    }

    // Font 에셋이다. 비면 호스트의 기본 글꼴이다. soft 참조라 위젯 에셋과 함께 읽히지 않는다.
    // 화면에 붙으면 호스트의 글꼴 소스가 읽고, 그동안 글자는 그려지지 않는다. Font가 아닌 에셋이나
    // 읽지 못한 에셋은 호스트 기본 글꼴로 그리고 Warning을 남긴다. 대표 객체를 쓰므로 객체 경로는
    // 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Font", DisplayName = "Font Family",
                   Help = "Font asset to draw with; empty uses the default font.")
    SoftObjectRef<Object> asset;
    // 글꼴 안 typeface의 이름이다(예: "Bold"). 대소문자를 가리지 않는다. 비면 Regular다. 글꼴에 그
    // 이름이 없으면 첫 entry다. "None"은 이름을 보지 않고 첫 entry를 고른다(UE의 None).
    ROCKS_PROPERTY(Edit, Category = "Font",
                   Help = "Name of the typeface in the font; empty uses Regular.")
    String typeface;
    // 1/1000 em 자간이다(UE LetterSpacing).
    ROCKS_PROPERTY(Edit, Category = "Font", DisplayName = "Letter Spacing", Min = -1000,
                   Max = 10000)
    int32 letterSpacing = 0;
    // 가짜 기울임 양이다(UE SkewAmount). 0이면 기울이지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Font", DisplayName = "Skew Amount", Min = -5, Max = 5)
    float skew = 0;

    // other의 값을 이 값의 allocator로 복사한다. 실패(OutOfMemory)하면 값은 그대로다.
    Result<void> TryAssign(const WidgetFont& other) noexcept;
    bool operator==(const WidgetFont& other) const noexcept;
};

// font의 size 크기 글꼴 지정이다. typeface 이름을 프로세스의 typeface 테이블에서 찾는다(처음 보는
// 이름은 더한다). 외곽선은 비어 있다. 오류: 유한하지 않거나 0 이하인 크기, 유한하지 않은 skew,
// 잘못된 UTF-8 이름은 InvalidArgument, 그 밖은 FindOrAddTypeface의 오류다.
//
// 사용 예:
//   auto style = ToFontStyle(font_, fontSize_);
//   if (style) { (void)label.BindText(text, shaper, style.Value()); }
ROCKS_UIWIDGET_API Result<FontStyle> ToFontStyle(const WidgetFont& font, float size) noexcept;

} // namespace rocks::ui
