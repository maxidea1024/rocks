#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// 텍스트 라이브러리(ICU)의 자료다(Docs/Design/Font 15.3절): 줄과 단어의 경계 규칙, 태국어와 CJK
// 사전이다. 엔진 에셋 하나(TextLibraryDataPath)뿐이고, 게임의 글꼴 서비스가 시작할 때 읽어
// text::InitializeTextLibraries에 넘긴다.
//
// engine-font-content 명령이 엔진의 ICU 자료 파일로 만든다. 새로 만들거나 임포트하지 않는다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
ROCKS_CLASS()
class ROCKS_FONT_API TextLibraryData final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit TextLibraryData(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // ICU 자료 파일(icudt<판>l.dat)의 byte 그대로다. 서버 쿠킹에서는 비어 있다.
    ROCKS_PROPERTY() BulkDataRef data;
};

} // namespace rocks
