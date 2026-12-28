#pragma once

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/ContentHash.h>
#include <EditorBackend/Transactions/ObjectCapture.h>
#include <Object/EditorWriteObserver.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class TransactionHistory;

// 버튼 함수가 도는 동안 바뀔지 모르는 객체의 앞 값을 뜨고, 끝난 뒤 달라진 필드만 남긴다
// (Docs/Design/ScriptRuntime/55-EI13.ko.md 55.4절 b2b-D3–D5). 누르기 하나에 하나를 만든다. 소유
// 스레드 전용이고 history보다 먼저 부순다.
//
// 사용 예:
//   ButtonPressRecorder recorder(allocator, history);
//   {
//       EditorScriptScope scope(registry, recorder);
//       ... 버튼 함수를 부른다 ...
//   }
//   auto changed = recorder.KeepChanges();
//   auto recorded = history.RecordCaptured(id, recorder.Captures());
class ButtonPressRecorder final : public EditorWriteObserver {
public:
    ButtonPressRecorder(Allocator& allocator, TransactionHistory& history) noexcept;

    // 처음 알려진 객체면 뜬다. 저장하지 않는 객체는 뜨지 않고 성공이다. 뜰 수 없는 객체는 확실한
    // 쓰기에만 그 오류로 막고, 읽기만 했을 수 있는 MayWrite는 받아 두었다가 KeepChanges가
    // 달라졌는지 본다. 고칠 수 없는 패키지의 객체에 확실한 쓰기가 오면 PermissionDenied다.
    // 달라졌는지 볼 수 없는 객체는 언제나 오류다.
    Result<void> OnBeforeWrite(ObjectHandle object,
                               EditorWriteCertainty certainty) noexcept override;
    // 함수가 만든 객체는 뜨지 않는다. 앞 값이 없어 되돌리거나 다시 할 것이 없다.
    Result<void> OnCreated(ObjectHandle object) noexcept override;

    // 구간을 닫은 뒤 한 번 부른다. 알려진 객체를 다시 encode해 달라진 필드만 Captures에 남긴다.
    // 견주지 못한 객체는 뜬 필드를 모두 남긴다(되돌릴 수 있게). 함수 안의 편집이 열린 Transaction에
    // 기록한 필드는 값이 같아도 남긴다. 그 기록은 중간 값을 담아, 앞 값이 없으면 되돌린 뒤의 값이
    // 누르기 전과 달라진다. 누르기의 Transaction이 열려 있을 때 부른다.
    //
    // 오류: 고칠 수 없는 패키지의 객체가 달라졌음 PermissionDenied, 뜨지 못한 객체가 달라졌음은 그
    // 뜨기 오류, 견주지 못함(할당 실패 등)은 그 오류. 객체나 그 참조 대상이 이미 없어 encode하지
    // 못한 것은 실패가 아니다. 실패해도 Captures는 되돌리는 데 쓸 수 있다.
    Result<void> KeepChanges() noexcept;

    // 뜬 객체들이다. 빈 것이 섞여 있다.
    Span<ObjectCapture> Captures() noexcept {
        return captures_.View();
    }

    uint32 ChangedCount() const noexcept;

    // 뜨지 못한 객체가 바뀌었을 수 있는지다. 참이면 누르기를 온전히 되돌렸다고 할 수 없고, 그
    // 객체의 패키지는 이미 dirty다.
    bool MissedChange() const noexcept {
        return missed_;
    }

private:
    // 필드 하나의 저장되는 내용이다.
    struct FieldMark {
        Guid field{};
        bool present = false;
        uint32 wireType = 0;
        ContentHash hash{};
        // 함수 안의 편집이 이 필드를 기록했다(KeepChanges가 앞 표지에 적는다).
        bool recorded = false;

        bool SameContent(const FieldMark& other) const noexcept {
            return field == other.field && present == other.present && wireType == other.wireType &&
                   hash == other.hash;
        }
    };

    // 알려진 객체 하나다. captures_의 같은 색인이 그 앞 값이다.
    struct Watched {
        ObjectHandle object{};
        // 처음 알려진 때의 내용이다.
        Array<FieldMark> marks;
        // 뜨지 못한 오류다(captures_의 자리는 비었다).
        ErrorCode captureError = ErrorCode::None;
        // 내용을 읽지 못한 오류다(marks는 비었다). 달라졌는지 알 수 없다.
        ErrorCode markError = ErrorCode::None;
    };

    // known_의 값 가운데 watched_ 색인이 아닌 것이다: 볼 필요가 없는 객체와, 자리를 잡지 못해 앞
    // 값을 모르는 객체.
    static constexpr uint32 SkippedObject = NumericLimits<uint32>::Max();
    static constexpr uint32 UnknownObject = SkippedObject - 1;

    // object를 뜨고 watched_ 색인이나 SkippedObject를 준다. 오류는 자리를 잡지 못한 할당 실패다.
    Result<uint32> Watch(ObjectHandle object) noexcept;
    // 뜨지 못한 object가 바뀌었을 수 있다고 적고 패키지를 dirty로 둔다.
    void Miss(ObjectHandle object) noexcept;
    // 열린 Transaction이 기록한 필드의 앞 표지에 recorded를 적는다.
    Result<void> MarkRecordedFields() noexcept;
    // object의 저장되는 필드마다 내용 표지를 marks에 채운다.
    Result<void> MarkFields(ObjectHandle object, Array<FieldMark>& marks) noexcept;
    static Result<uint32> NumberReference(ObjectHandle target, bool weak, void* user) noexcept;

    Allocator& allocator_;
    TransactionHistory& history_;
    HashMap<ObjectHandle, uint32> known_;
    // 참조 대상의 번호다(누르기 앞뒤에서 같은 대상은 같은 번호).
    HashMap<ObjectHandle, uint32> numbers_;
    Array<Watched> watched_;
    Array<ObjectCapture> captures_;
    bool missed_ = false;
};

} // namespace rocks::editor
