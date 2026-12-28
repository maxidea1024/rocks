#pragma once

#include "CodeFormatScan.h"

#include <Core/Text/StringBuilder.h>

// 읽은 `Format` 호출의 패턴과 인자를 견준다(Docs/Design/Localization 7.7절 text-check (3a) —
// LZ21a). 다른 파일의 헤더에 있는 상수까지 찾는다. 모듈 안에서만 쓴다.
namespace rocks {

// 읽은 파일 하나다. root·domain은 그 파일의 모듈이다(TextToolCommand::Roots의 자리 — 같은 모듈의
// 상수를 먼저 찾는다).
struct CodeFormatFile {
    CodeFormatFile() noexcept;

    // 진단에 적을 경로다.
    String path;
    usize root = 0;
    usize domain = 0;
    CodeFormatScanResult scan;
};

// 상수까지 찾은 호출이다. 뷰와 포인터는 matcher가 받은 files를 가리킨다.
struct ResolvedFormatCall {
    ResolvedFormatCall() noexcept;

    // None이 아니면 호출을 다 대조하지 못했다. 그래도 patterns에 든 것은 견줄 수 있다.
    CodeFormatGap gap = CodeFormatGap::None;
    // 문구 후보다(이름은 없다). 인자를 따라가지 못했으면 비어 있다.
    Array<const CodeFormatPattern*> patterns;
    Array<StringView> arguments;
};

// 상수를 찾는다. files는 이 객체보다 오래 살고 바뀌지 않는다.
//
// 사용 예:
//   const CodeFormatMatcher matcher(files);
//   ResolvedFormatCall resolved;
//   if (auto done = matcher.Resolve(files[0], files[0].scan.calls[0], resolved); !done) { … }
class CodeFormatMatcher {
public:
    explicit CodeFormatMatcher(Span<const CodeFormatFile> files) noexcept : files_(files) {
    }

    // file 안의 호출 call의 이름을 모두 찾아 out을 채운다(out을 먼저 비운다). 오류: 할당 실패.
    Result<void> Resolve(const CodeFormatFile& file, const CodeFormatCall& call,
                         ResolvedFormatCall& out) const noexcept;

private:
    // file에서 written으로 쓴 상수다: 같은 모듈의 헤더에서 먼저 찾고, 없으면 모든 헤더에서 찾는다.
    // 없거나 여럿이면 null이다. isText면 문구 상수(배열 여부가 isArray와 같은 것), 아니면 글자
    // 상수다.
    const CodeFormatConstant* Find(const CodeFormatFile& file, StringView written, bool isText,
                                   bool isArray) const noexcept;

    Span<const CodeFormatFile> files_;
};

// source의 인자 이름 집합과 넘긴 이름 arguments를 견줘 problem(비운 뒤 쓴다)에 적는다:
// `missing 'Count', 'Name', unused 'Other', repeated 'Name'`. 맞으면 비어 있다. source의 서식
// 문법이 틀리면 false다(problem은 비어 있다). 오류: problem의 할당 실패.
Result<bool> CompareFormatArguments(StringView source, Span<const StringView> arguments,
                                    StringBuilderBase& problem) noexcept;

} // namespace rocks
