#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 에셋 참조 글을 나눈 것이다(ParseAssetReference — 글의 부분을 가리킨다, 글보다 오래 쓰지 않는다).
struct AssetReferenceParts {
    // 타입 도구 이름이다(논리 경로만 있는 글이면 비었다).
    StringView toolName{};
    StringView path{};
};

// 에셋 참조 글을 만든다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.11절 4 — UE
// FAssetData::GetExportTextName `<클래스>'<경로>'`). out 끝에 붙인다. Asset Browser Copy
// Reference가 고른 에셋마다 한 줄씩 쓴다.
//
// 사용 예:
//   String line(allocator);
//   (void)FormatAssetReference("Material", "/Game/Materials/M_Rock", line);
//   // line == "Material'/Game/Materials/M_Rock'"
//
// 오류: 빈 도구 이름·빈 경로 InvalidArgument, 할당 실패.
ROCKS_EDITORFRAMEWORK_API Result<void> FormatAssetReference(StringView toolName, StringView path,
                                                            String& out) noexcept;

// 에셋 참조 글을 나눈다. 앞뒤 공백을 무시하고 `<도구 이름>'<경로>'`와 경로만 있는 글 둘 다
// 받는다(Inspector Paste — 33.4절 5). 경로가 논리 경로인지는 보지 않는다(쓰는 쪽이 ParseLogicalPath
// 로 본다).
//
// 오류: 빈 글·빈 경로·짝이 맞지 않는 따옴표(끝 따옴표 없음, 따옴표 뒤 글, 도구 이름 없는 따옴표)
// InvalidArgument.
ROCKS_EDITORFRAMEWORK_API Result<AssetReferenceParts> ParseAssetReference(StringView text) noexcept;

} // namespace rocks::editor
