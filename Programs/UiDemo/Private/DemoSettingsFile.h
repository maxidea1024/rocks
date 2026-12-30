#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>

namespace rocks::ui {

// UiDemo 사용자 파일 하나의 읽기·쓰기 규칙이다(Docs/Design/UiToolkit 25.7·34.8절 —
// DemoColorThemes와 같은 규칙을 배치·편집기 설정이 함께 쓴다): Saved/UiDemo/<name>을 읽고, 있던
// 파일을 읽지 못했으면(크기 초과·공유 위반·권한) 그 파일을 덮어쓰지 않는다. 내용이 손상이라고
// 호출자가 알리면(MarkCorrupt) 첫 쓰기 전에 원본을 <corruptName>으로 남기고, 남기지 못하면 쓰지
// 않는다. 쓰기는 원자적이다. 실패는 모두 이 객체가 Error 로그로 남긴다(호출자는 결과로 종료 코드만
// 정한다).
//
// 사용 예:
//   DemoSettingsFile file(allocator, "KeyBindings.json5", "KeyBindings.corrupt.json5");
//   bool exists = false;
//   if (file.Read(exists) && exists && !Apply(file.Text())) { file.MarkCorrupt(); }
//   (void)file.Write(text.View());
class DemoSettingsFile {
public:
    DemoSettingsFile(Allocator& allocator, StringView name, StringView corruptName) noexcept;

    // 파일을 읽는다(없으면 exists 거짓). 읽기 실패는 로그를 남기고 이 파일 쓰기를 막는다(거짓).
    bool Read(bool& exists) noexcept;
    // 읽은 내용이다(Read가 참이고 exists일 때).
    StringView Text() const noexcept;
    Span<const uint8> Bytes() const noexcept;
    // 읽은 내용이 손상이었다(첫 쓰기 전에 원본을 남긴다).
    void MarkCorrupt() noexcept;
    // 원자적으로 쓴다. 읽지 못한 파일이면 처음 한 번 로그를 남기고 Unsupported, 손상 원본을 남기지
    // 못하면 그 오류, 쓰기 실패는 그 오류다.
    Result<void> Write(Span<const uint8> bytes) noexcept;
    Result<void> Write(StringView text) noexcept;
    StringView Name() const noexcept;

private:
    Allocator& allocator_;
    StringView name_;
    StringView corruptName_;
    // 읽은 원본 바이트다(손상이면 첫 쓰기 전에 남긴다).
    Array<uint8> original_;
    bool corrupt_ = false;
    // 시작 때 있던 파일을 읽지 못했다(덮어쓰지 않게 쓰기를 막는다)·그 까닭을 한 번 남겼다.
    bool unreadable_ = false;
    bool unreadableReported_ = false;
};

} // namespace rocks::ui
