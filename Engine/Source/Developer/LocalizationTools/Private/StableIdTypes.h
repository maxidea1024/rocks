#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <LocalizationTools/MetadataTextGather.h>

// 안정 ID 등록 파일(`<모듈>.rocksids.json` — MetaCompiler `ids` 도구가 쓴다)에서 모듈에 귀속된
// 타입을 읽는다(Docs/Design/Localization 7.3절 "LZ5a2d2a 구현 규칙" — 귀속 파일 읽기). text-sync가
// 메타데이터를 모을 때 모듈마다 부른다. 모듈 안에서만 쓴다(내보내지 않는다).
namespace rocks {

// 귀속 파일의 오류 하나다. 행·열은 1부터(JsonPosition — 열은 code point)이고 메시지는 영어다.
struct StableIdFileError {
    StableIdFileError() noexcept;

    uint32 line = 0;
    uint32 column = 0;
    String message;
};

// bytes(파일 전체)를 엄격한 JSON으로 읽어 retired가 아닌 `type` 항목을 파일 순서대로 types 끝에
// 더한다. 꼴 오류는 멈추지 않고 errors에 모두 더한다(파싱 오류는 하나 — 그 자리). 오류가 있어도
// 맞는 항목은 types에 들어간다(부른 쪽이 errors를 보고 동기화하지 않는다).
//
// 사용 예:
//   Array<MetadataGatherType> types(TextAllocator());
//   Array<StableIdFileError> errors(TextAllocator());
//   if (auto read = ReadStableIdTypes(text, types, errors); !read) { /* 할당 실패 */ }
//
// 오류: 할당 실패(JSON 읽기의 OutOfMemory 포함)뿐이다.
Result<void> ReadStableIdTypes(StringView bytes, Array<MetadataGatherType>& types,
                               Array<StableIdFileError>& errors) noexcept;

} // namespace rocks
