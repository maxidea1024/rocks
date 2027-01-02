#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Memory/Allocator.h>
#include <Font/FontCharacter.h>
#include <Font/FontPageInfo.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Texture/Texture.h>

namespace rocks {

// 미리 구운 글꼴의 문자 표와 페이지다(UE UFont의 Offline 필드 — Docs/Design/Font 4.3.2절). 글꼴
// 임포트가 만든다.
ROCKS_STRUCT()
struct PrebakedFontData {
    ROCKS_GENERATED_BODY()

    explicit PrebakedFontData(Allocator& allocator) noexcept
        : characters(allocator), pages(allocator), pageInfos(allocator), codePointMap(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Prebaked Font") Array<FontCharacter> characters;
    // 페이지 텍스처다. Font 옆의 다른 패키지다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Prebaked Font") ObjectRefArray<Texture2D> pages;
    // pages와 같은 순서와 수다. 문자 칸은 이 크기를 기준으로 한다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Prebaked Font") Array<FontPageInfo> pageInfos;
    // 페이지의 거리장이 0(바깥)과 1(안쪽)에 닿는 거리(화소)다. 0.5가 글자의 경계다. 0이면 페이지는
    // 거리장이 아니라 글자의 마스크다. 거리장과 alphaOnly로 구운 마스크는 한 채널(R)로 쿠킹되고
    // (머티리얼은 네 채널에 복제해 읽는다), 나머지 마스크는 A에 있다.
    // 예: 두께 t 화소의 바깥 외곽선은 0.5 - 0.5 * t / distanceFieldRadius부터다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Prebaked Font") float distanceFieldRadius = 0.0f;
    // code point → characters의 번호다. 비면 code point가 곧 번호다. 글꼴 임포트는 늘 채우고 구운
    // 문자만 넣는다. 없는 문자는 U+007F의 칸으로 그린다. 없는 제어 문자는 그리지 않는다.
    ROCKS_PROPERTY() OrderedMap<uint32, uint16> codePointMap;

    ROCKS_PROPERTY(Edit, Category = "Prebaked Font") float emScale = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Prebaked Font") float ascent = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Prebaked Font") float descent = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Prebaked Font") float leading = 0.0f;
    // 문자 사이에 늘 더하는 간격(화소)이다.
    ROCKS_PROPERTY(Edit, Category = "Prebaked Font") int32 kerning = 0;
};

} // namespace rocks
