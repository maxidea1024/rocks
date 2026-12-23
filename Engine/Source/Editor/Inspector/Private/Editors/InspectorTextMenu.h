#pragma once

#include "ValueEditorSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>

namespace rocks::editor {

// Text 값 칸의 메뉴 "Localize" 체크 상태다(UE GetLocalizableCheckState — 모든 대상이 번역 대상이면
// On, 모두 Invariant면 Off, 섞이면 Mixed).
enum class InspectorLocalizeState : uint8 {
    On,
    Off,
    Mixed
};

// Text 값 칸(원문 칸 + 고급 메뉴)의 값·동작 상태다(Docs/Design/Localization 6.4절 "LZ5c1 구현
// 규칙" — UE STextPropertyEditableTextBox). 칸·메뉴 단추가 SharedPtr로 함께 쥐고, 위젯 없이도
// 부를 수 있다(시험). 동작은 모두 FieldHandle::SetText 한 번(한 undo)이고, 대상마다 지금 형태를
// 보고 대상별 요청을 만든다(바꿀 것이 없는 대상은 Keep).
//
// 대상 값의 종류: 빈 값·에셋 문구(Localized)·번역 안 함(Invariant)은 원문을 편집할 수 있고,
// 코드 문구(CodeLiteral)는 원문이 키의 것이라 읽기 전용(Unlink로 에셋 문구가 된다), 잎 형태가
// 없는 값(Format·숫자 이력·메타데이터 문구 — TryGetPersistentForm이 실패)은 아무 동작도 없다.
// 대상 가운데 하나라도 코드 문구나 잎 형태가 없는 값이면 원문 칸은 읽기 전용이다(UE
// IsSourceTextReadOnly).
//
// 사용 예(값 칸 공장):
//   auto state = SharedPtr<InspectorTextMenu>::TryMake(allocator, allocator, handle, readOnly);
//   if (auto read = state.Value()->Refresh(); !read) { return read; }
//   auto set = state.Value()->Commit("Hello {Name}");   // 서식 오류면 Error()가 문구를 가진다
//
// 수명: handle의 원본은 이 객체보다 오래 산다(값 칸 공장 규칙). UI 스레드 전용이다.
class InspectorTextMenu {
public:
    InspectorTextMenu(Allocator& allocator, const FieldHandle& handle, bool readOnly) noexcept;

    const FieldHandle& Handle() const noexcept {
        return handle_;
    }

    // 대상 값을 다시 읽고 오류 표시를 지운다(칸 만들기·다시 보이기). 읽지 못하면 모든 동작이
    // 꺼진다(읽기 오류는 결과로도 돌려준다).
    Result<void> Refresh() noexcept;
    // 대상 값만 다시 읽는다(오류 문구는 둔다 — 메뉴 열기·동작 앞뒤). 오류는 Refresh와 같다.
    Result<void> Reload() noexcept;

    // 행의 읽기 전용 여부를 바꾼다(다시 보이기 — 행 설명이 바뀌었을 때).
    void SetReadOnly(bool readOnly) noexcept {
        readOnly_ = readOnly;
    }

    // 동작(확정·메뉴) 뒤 값·오류 문구가 바뀌었을 때 부른다(칸이 상자·단추를 맞춘다 — 초점이 남은
    // 상자는 원본의 다시 보이기가 넘기므로). 묶은 쪽은 이 객체를 강하게 쥐지 않는다(순환 금지).
    void SetOnChanged(Delegate<void()> onChanged) noexcept {
        onChanged_ = Move(onChanged);
    }

    // 대상마다 원문이 다른지다(칸은 빈 글자 + "Multiple Values" — UE GetTextValue는 원문 글자를
    // 비교한다, 원문이 같고 id만 다르면 칸은 그 원문).
    bool IsUndetermined() const noexcept {
        return undetermined_;
    }

    // 칸이 원문을 편집할 수 있는지다(읽기 전용 행이 아니고, 읽었고, 모든 대상이 빈 값·에셋
    // 문구·Invariant).
    bool CanEditSource() const noexcept;
    // 칸에 보일 원문이다(첫 대상의 원문 패턴 — 다르면 빈 글자). 다음 Refresh까지 유효하다.
    StringView Source() const noexcept;

    InspectorLocalizeState LocalizeState() const noexcept;
    // 모든 대상이 번역 대상인지다(단추 아이콘 — 아니면 경고 아이콘, UE IsTextLocalizable).
    bool IsLocalizable() const noexcept {
        return LocalizeState() == InspectorLocalizeState::On;
    }

    // Localize·Code Text 동작을 할 수 있는지다(읽기 전용 행이 아니고 모든 대상에 잎 형태가
    // 있음).
    bool CanChangeForm() const noexcept;
    // Unlink를 할 수 있는지다(CanChangeForm이고 코드 문구 대상이 있음).
    bool CanUnlink() const noexcept;

    // 동작은 모두 대상 값을 먼저 다시 읽고(지난 확정 뒤 초점이 남아 다시 보이기를 받지 못한
    // 칸도 지금 값으로 정한다) 명령 뒤에도 다시 읽는다. 다시 읽기 실패는 그 오류다.
    //
    // 원문 칸 확정이다(UE OnTextCommitted — 형태 유지: Invariant 대상은 Invariant, 나머지는 에셋
    // 문구, 원문이 이미 text인 대상은 그대로 — UE 1175–1179행). 에셋 문구가 될 대상이 있으면 서식
    // 문법을 먼저 보고, 틀리면 명령 없이 Error()에 문구를 두고 InvalidArgument다. 오류: 원문을
    // 편집할 수 없음 PermissionDenied, 그 밖은 SetText와 같다. 명령 거부는 결과 안이다(거부면
    // Error()가 거부 문구다).
    Result<CommandResult> Commit(StringView text) noexcept;
    // Localize 체크다(UE HandleLocalizableCheckStateChanged): 켜면 Invariant 대상을 같은 원문의
    // 에셋 문구로, 끄면 에셋·코드 문구 대상을 지금 원문의 Invariant로 바꾼다. 빈 값은 형태가 없는
    // 빈 Text 하나라 그대로 둔다(끌 수 없다 — 체크는 On으로 남는다). 오류: CanChangeForm이
    // 거짓이면 PermissionDenied.
    Result<CommandResult> SetLocalizable(bool localizable) noexcept;
    // 모든 대상을 코드 문구 key로 바꾼다. 오류: CanChangeForm이 거짓이면 PermissionDenied, 그 밖은
    // SetText와 같다(없는 키는 거부 — 결과 안).
    Result<CommandResult> PickCode(StringView key) noexcept;
    // 코드 문구 대상을 같은 원문의 에셋 문구(새 id)로 바꾼다. 오류: CanUnlink가 거짓이면
    // PermissionDenied.
    Result<CommandResult> Unlink() noexcept;

    // 메뉴·툴팁 읽기 전용 줄이다(보이는 창 언어로 풀리는 Text — 대상마다 다르면 "Multiple
    // Values — 원문 줄은 원문이 다를 때, 식별·표시 줄은 값이 다를 때, 읽지 못했거나 빈 값이면 빈
    // Text). 식별: 코드 문구 "Key <키>", 에셋 문구 "Id <Guid>",
    // Invariant "Not localized". 원문: 첫 대상의 원문 그대로. 표시: 첫 대상의 값 Text 자체(창
    // 언어의 번역, 없으면 원문 — 해석은 보이는 레이블 몫). 오류: Guid 글자 할당 실패.
    Result<Text> IdentityText() const noexcept;
    Text SourceText() const noexcept;
    Text ShownText() const noexcept;
    // 칸 툴팁이다(세 줄 — UE GetTextToolTip, 식별 줄이 없으면 두 줄, 빈 값·읽지 못함은 빈 Text —
    // 툴팁 없음). 오류는 IdentityText와 같다.
    Result<Text> ToolTip() const noexcept;
    // 지금 코드 문구 키다(모든 대상이 같은 코드 문구일 때만 — 아니면 빈 글자, Code Text 콤보 고름).
    StringView CodeKey() const noexcept;

    // 서식 오류·거부 문구다(없으면 빈 Text — 칸 오류 표시).
    const Text& Error() const noexcept {
        return error_;
    }

private:
    // 대상 값 하나의 종류다.
    enum class Kind : uint8 {
        Empty,
        Invariant,
        Localized,
        Code,
        Other
    };

    Kind KindAt(usize index) const noexcept;
    bool AnyKind(Kind kind) const noexcept;
    bool AllEditable() const noexcept;
    // requests로 SetText를 부르고 거부·실패면 오류 문구를 둔다. 뒤에 다시 읽고 알린다.
    Result<CommandResult> Send(Span<const TextEditRequest> requests) noexcept;
    // 오류 문구를 두고 알린다(명령 전 거부).
    void ShowError(Text error) noexcept;
    void NotifyChanged() noexcept;

    Allocator& allocator_;
    FieldHandle handle_;
    bool readOnly_ = false;
    bool readable_ = false;
    // 원문이 다르다(칸).
    bool undetermined_ = false;
    // 값(id 포함)이 다르다(식별·표시 줄·코드 문구 키).
    bool mixed_ = false;
    Array<FieldValue> values_;
    Text error_{};
    Delegate<void()> onChanged_;
};

} // namespace rocks::editor
