#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <Font/PrebakedFontImportOptions.h>

// 미리 구운 글꼴의 옵션을 검사해 실제로 쓸 값으로 바꾼다(Docs/Design/Font 16.3·16.6·16.7절).
namespace rocks::prebaked_font {

// 실제로 굽는 값이다. 사용자가 준 옵션은 임포트 기록에 그대로 남는다.
struct BakeSettings {
    int32 subFaceIndex = 0;
    int32 height = 16;
    // 글자를 몇 배로 그려서 줄이는지다. 마스크면 1이다.
    int32 scale = 1;
    bool antialiasing = true;
    bool hinting = true;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool dropShadow = false;
    bool symbolCharacters = false;
    bool distanceField = false;
    // 페이지의 RGB가 흰색이고 A만 뜻이 있다. 거짓이면 RGB에 색이 있다.
    bool alphaOnly = false;
    LinearColor color{1.0f, 1.0f, 1.0f, 1.0f};
    int32 pageWidth = 256;
    int32 pageMaxHeight = 256;
    int32 paddingX = 1;
    int32 paddingY = 1;
    // 거리장에서 칸의 둘레로 더 적는 화소다. 마스크면 0이다.
    int32 marginX = 0;
    int32 marginY = 0;
    FontBoxExtension extendBox;
    int32 kerning = 0;
    // 거리장이 0이나 1에 닿는 거리(줄인 화소)다. 마스크면 0이다.
    float distanceFieldRadius = 0.0f;
};

// options를 검사하고 out을 채운다. 명령과 임포트 기록에서 온 값은 Min·Max가 지켜지지 않으므로 모두
// 본다. 거리장을 껐으면 거리장의 칸은 보지 않는다. 틀리면 InvalidArgument이고 옵션의 이름과 범위를
// 로그에 적는다.
ROCKS_FONTTOOLS_API Result<void> ResolveSettings(const PrebakedFontImportOptions& options,
                                                 BakeSettings& out) noexcept;

} // namespace rocks::prebaked_font
