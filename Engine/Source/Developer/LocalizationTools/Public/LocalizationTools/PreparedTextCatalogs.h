#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

// 만들어 두고 아직 쓰지 않은 쿠킹한 이진 catalog다(Docs/Design/Localization 7.6절 "LZ5b2c 구현
// 규칙"). PrepareTextCatalogs가 만들고 WriteTextCatalogs가 쓴다(TextCook.h). 데이터는 문구
// allocator에 둔다.
namespace rocks {

// 쓸 파일 하나다.
struct PreparedTextCatalog {
    ROCKS_LOCALIZATIONTOOLS_API PreparedTextCatalog() noexcept;

    // 언어다(정규화한 태그 — 원문 언어는 "en").
    String culture;
    // WriteTextCatalogs가 쓰는 파일 이름이다(`<언어>.textcat`).
    String name;
    // 파일 내용이다(WriteCatalogBinary).
    Array<uint8> bytes;
};

// 한 쿠킹의 파일 전부다. 비어 있으면 준비하지 않았거나 번역 오류가 있던 것이다(쓸 수 없다).
struct PreparedTextCatalogs {
    ROCKS_LOCALIZATIONTOOLS_API PreparedTextCatalogs() noexcept;

    // en.textcat 다음 언어 태그 byte 순이다.
    Array<PreparedTextCatalog> files;
};

} // namespace rocks
