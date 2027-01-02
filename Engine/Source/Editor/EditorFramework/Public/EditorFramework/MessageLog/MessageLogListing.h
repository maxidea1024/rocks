#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks {

class StringBuilderBase;

} // namespace rocks

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

// 메시지 하나의 심각도다(UE EMessageSeverity의 Error·Warning·Info).
enum class MessageLogSeverity : uint8 {
    Error,
    Warning,
    Info,
};

// 메시지의 위치다. 파일이면 path와 줄이고, 파일이 아닌 것(에셋, 그래프 노드)은 name만 줄 수 있다.
// 둘 다 비면 위치가 없다.
struct MessageLogLocation {
    StringView path{};
    // 경로 대신 보일 이름이다(비면 경로의 파일 이름과 줄).
    StringView name{};
    // 1부터다(0은 줄 위치 없음).
    uint32 line = 0;
    // 1부터다(0은 줄의 처음).
    uint32 column = 0;

    bool HasPath() const noexcept {
        return !path.IsEmpty();
    }

    bool HasText() const noexcept {
        return HasPath() || !name.IsEmpty();
    }
};

// listing이 보여 주는 메시지 하나다. 글은 view이고 listing의 Version이 바뀌기 전까지 유효하다.
struct MessageLogMessageView {
    MessageLogSeverity severity = MessageLogSeverity::Info;
    // 진단 코드다(비면 행에 칸이 없다).
    StringView code{};
    // 메시지 본문이다(한 줄로 보인다).
    StringView text{};
    MessageLogLocation location{};
};

// Message Log 패널에 보이는 메시지 목록 하나다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절
// d3-D1 — UE IMessageLogListing 대응). 모델을 가진 쪽이 구현한다(메시지를 복사해 쌓지 않는다).
// MessageLogRegistry에 이름으로 등록하면 패널 왼쪽 범주 목록에 오른다.
//
// 사용 예:
//   class BuildListing final : public MessageLogListing {
//       uint64 Version() const noexcept override { return results_.Version(); }
//       usize Count() const noexcept override { return results_.Count(); }
//       MessageLogMessageView At(usize index) const noexcept override { ... }
//       Result<void> AppendCopyText(usize index, StringBuilderBase& out) const noexcept override;
//   };
//   (void)registry.Register("Build", Text(BuildLogNameText), listing);
//
// 수명: 등록부에 있는 동안 산다(사라지기 전에 Unregister). UI 스레드에서만 부른다.
class MessageLogListing {
public:
    virtual ~MessageLogListing() = default;

    // 메시지나 상태 글이 바뀔 때마다 오르는 값이다(패널이 다시 지을지 본다).
    virtual uint64 Version() const noexcept = 0;
    // 메시지 수다.
    virtual usize Count() const noexcept = 0;
    // index(< Count) 메시지다.
    virtual MessageLogMessageView At(usize index) const noexcept = 0;
    // index 메시지의 복사 글(한 줄, 줄바꿈 없이)을 out에 덧붙인다(Copy·Ctrl+C). 실패는 builder
    // 계약대로다.
    virtual Result<void> AppendCopyText(usize index, StringBuilderBase& out) const noexcept = 0;

    // 메시지 목록 아래 줄의 상태 글이다(compile 중·빠진 메시지 등). 무효 Text면 칸이 없다.
    virtual Text StatusText() const noexcept {
        return Text();
    }

    // 상태 글의 툴팁이다. 무효 Text면 줄여 보일 때만 전체 글을 툴팁으로 보인다.
    virtual Text StatusToolTip() const noexcept {
        return Text();
    }

    // 메시지가 없을 때 화면이 "없음" 안내 글을 보일지다. 아직 만들지 못한 목록이면 거짓이다(까닭은
    // StatusText에 적는다).
    virtual bool ShowsEmptyText() const noexcept {
        return true;
    }

    // 사용자가 비울 수 있는 목록인지다(UE FMessageLogInitializationOptions::bAllowClear). 참이면
    // 목록 아래에 "CLEAR" 버튼이 있다.
    virtual bool AllowsClear() const noexcept {
        return false;
    }

    // AllowsClear가 참인 목록의 메시지를 모두 지우고 Version을 올린다.
    virtual void Clear() noexcept {
    }

    // index 메시지의 위치를 listing이 여는지다(물체·에셋처럼 파일이 아닌 위치 — Docs/Design/Ignis
    // 14.16.7절). 참이면 위치 글 누르기와 행 메뉴가 Open을 부르고, 거짓이면 location의 파일을 소스
    // 편집기로 연다.
    virtual bool CanOpen(usize index) const noexcept {
        (void)index;
        return false;
    }

    // CanOpen이 참인 메시지의 위치를 연다. 열지 못하면 listing이 까닭을 로그에 남긴다.
    virtual void Open(usize index) noexcept {
        (void)index;
    }

    // CanOpen이 참인 메시지의 행을 두 번 눌렀다. 위치 글 누르기와 다른 곳을 열 listing만 바꾼다.
    virtual void OpenDoubleClicked(usize index) noexcept {
        Open(index);
    }

    // index 메시지를 고른 행 메뉴의 여는 항목 글이다. 무효 Text면 "Open Source"다.
    virtual Text OpenLabel(usize index) const noexcept {
        (void)index;
        return Text();
    }

    // 행 메뉴(Copy·여는 항목 뒤)에 이 listing의 항목을 더한다. selected는 고른 메시지
    // index다(보이는 순서, 비지 않음). index는 이 호출 동안만 맞다: 항목은 필요한 값(예: 은퇴 항목
    // 글)을 복사해 쥐고, 실행 때 Version()이 지을 때와 다르면 아무것도 하지 않는다(메뉴가 열린
    // 동안 목록이 바뀔 수 있다 — Docs/Design/ScriptRuntime/37-EI6f4d.ko.md d3 재리뷰 N1).
    virtual void AddRowMenuEntries(ui::MenuBuilder& menu, Span<const usize> selected) noexcept {
        (void)menu;
        (void)selected;
    }
};

} // namespace rocks::editor
