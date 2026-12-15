#pragma once

#include "PlumeFrontGatheredRead.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 모은 표다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md PU4d4c1).
// 이름마다 처음 기록 하나만 두고, 저장 기본값 byte는 한 곳에 모아 둔다. 모으기 번역이 채우고
// 다음 번역이 CopyFrom으로 받는다.
class FrontGatheredTable {
public:
    explicit FrontGatheredTable(Allocator& allocator) noexcept;

    // name의 기록이다. 없으면 nullptr이다.
    const FrontGatheredRead* Find(Name name) const noexcept;

    // read의 저장 기본값 byte다(hasDefault가 거짓이면 빈 범위).
    Span<const uint8> DefaultBytes(const FrontGatheredRead& read) const noexcept;

    // 기록을 더한다. 이미 있는 이름은 그대로 둔다(처음 기록이 이긴다 — 번역 차례가 같으므로
    // 다음 번역의 처음 기록과 같다). defaultBytes가 비지 않으면 hasDefault를 세운다. 메모리가
    // 모자라면 false다.
    bool Note(FrontGatheredRead read, Span<const uint8> defaultBytes) noexcept;

    // other 전체로 바꾼다. 메모리가 모자라면 false다.
    bool CopyFrom(const FrontGatheredTable& other) noexcept;

    usize Size() const noexcept {
        return reads_.Size();
    }

private:
    Array<FrontGatheredRead> reads_;
    Array<uint8> bytes_;
};

} // namespace rocks::plume_compiler_detail
