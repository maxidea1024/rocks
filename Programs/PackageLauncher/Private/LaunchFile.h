#pragma once

#include "LaunchFileError.h"

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::launcher {

// 무엇을 어떤 인자로 띄울지 적은 파일(<이름>.launch.txt)의 내용이다. 첫 줄은 실행 파일이고 나머지는
// 한 줄에 인자 하나다(Docs/Design/PackageLauncher.ko.md 2절).
//
// 사용 예:
//   LaunchFile file(allocator);
//   if (const LaunchFileError error = file.Parse(text); error != LaunchFileError::None) { ... }
//   Start(file.Executable(), file.Arguments());
class LaunchFile {
public:
    // 건너뛰는 줄(빈 줄, 주석)까지 센 상한이다.
    static constexpr usize MaxLines = 64;
    static constexpr uint64 MaxBytes = 16 * 1024;

    // allocator는 이 객체보다 오래 살아야 한다.
    explicit LaunchFile(Allocator& allocator) noexcept;

    // text 전체를 읽는다. 실패하면 내용은 비어 있다. text는 부르는 동안만 쓴다.
    LaunchFileError Parse(StringView text) noexcept;

    // 이 폴더 기준의 실행 파일 경로다. 구분자는 `\`로 바꿔 둔다.
    StringView Executable() const noexcept {
        return executable_.View();
    }

    const Array<String>& Arguments() const noexcept {
        return arguments_;
    }

private:
    LaunchFileError AddLine(StringView line) noexcept;

    Allocator& allocator_;
    String executable_;
    Array<String> arguments_;
};

} // namespace rocks::launcher
