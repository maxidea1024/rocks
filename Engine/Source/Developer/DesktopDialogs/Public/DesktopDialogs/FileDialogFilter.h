#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 파일 대화상자 형식 필터다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23장 STD55 — UE
// GenerateFactoryFileExtensions의 "이름 (*.ext;…)"). 대화상자가 쓰고, 화면 시험이 같은 문자열을
// 만들 수 있게 공개한다.
namespace rocks::desktop_dialogs {

// 형식 필터 하나다: 보일 이름(부르는 쪽이 Text를 푼 문자열 — 비면 안 된다)과 확장자(점 없이 —
// "png"). 빈 extensions는 모든 파일(`*.*`)이다. 두 view는 쓰는 동안 살아 있어야 한다.
//
// 형식 하나에 확장자 여럿은 한 목록으로 준다("All Import Files"는 모든 임포터 확장자를 합친 목록
// 하나 — 패턴 문자열을 이어 붙이면 구분자가 없다).
//
// 사용 예:
//   const StringView images[] = {"png", "tga"};
//   const FileDialogFilter filter{"Texture", images};
struct FileDialogFilter {
    StringView name;
    Span<const StringView> extensions;
};

// extensions의 패턴(`*.png;*.tga`)을 out 뒤에 붙인다. ASCII 대소문자만 다르게 겹친 확장자는 처음
// 것만 쓰고, 빈 목록은 `*.*`다.
// 오류: 빈 확장자와 `.`·`;`·`*`·`?`·`/`·`\`·`|`·공백·제어 문자가 든 확장자는 InvalidArgument(out은
// 그대로), 할당 실패는 OutOfMemory(out은 붙이던 중일 수 있다).
//
// 사용 예:
//   StringBuilder<128> pattern(allocator);
//   if (auto made = AppendFileDialogPattern(images, pattern); made) { /* "*.png;*.tga" */ }
ROCKS_DESKTOPDIALOGS_API Result<void> AppendFileDialogPattern(Span<const StringView> extensions,
                                                              StringBuilderBase& out) noexcept;

// filter의 보일 레이블(`Texture (*.png;*.tga)`)을 out 뒤에 붙인다. 이름이 비면 InvalidArgument,
// 나머지 오류는 AppendFileDialogPattern과 같다.
ROCKS_DESKTOPDIALOGS_API Result<void> AppendFileDialogLabel(const FileDialogFilter& filter,
                                                            StringBuilderBase& out) noexcept;

} // namespace rocks::desktop_dialogs
