#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/NativeClass.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

// 에셋 패키지 안에 객체를 만들고 지우며 실행 취소를 기록하는 진입점이다(Docs/Design/RocksStrata/
// 63-AssetSubobjects.ko.md). 글꼴의 보조 typeface처럼 에셋이 목록으로 잇는 객체를 편집하는 쪽이
// 쓴다. World 안 객체는 WorldEditing/StructuralEdits.h를 쓴다.
//
// 목록에서 빼기만 하면 객체가 파일에 남는다. 패키지 저장은 참조와 상관없이 패키지 안의 객체를 모두
// 쓰기 때문이다. 그래서 목록에서 뺀 객체는 DestroyAssetSubobjectsRecorded로 지운다.
//
// 공통 규칙:
// - 열린 Transaction이 있어야 한다. 그 안에서 목록 편집(EditCommands::EditFields)과 함께 써서 실행
//   취소 하나로 묶는다. 판 번호는 만들기와 지우기도 올리므로 묶은 편집은 AnyRevision으로 보낸다.
// - 되살린 객체는 앞과 같은 handle이다. 변경 통지 구독은 다시 한다(TransactionEvent::revived).
// - 소유 스레드 전용이다. 오류면 객체와 기록은 그대로다. 예외는 지운 뒤에 기록하지 못했을 때다:
//   지운 객체를 되살리고 패키지를 dirty로 둔다. 되살리지 못한 것은 Error 로그를 남기고 지워진 채
//   실행 취소할 수 없다.

// 하위 객체를 담는 목록의 자리다. 목록 필드를 가진 객체와 그 최상위 필드의 id다. 목록을 가진 객체는
// outer와 다를 수 있다(부모 노드가 목록을 가지고 Outer는 트리인 경우).
struct AssetSubobjectSlot {
    ObjectHandle holder{};
    Guid field{};
};

// 지울 객체 하나와 그것을 담던 자리다.
struct AssetSubobjectRemoval {
    ObjectHandle object{};
    AssetSubobjectSlot slot;
};

// outer 아래 name으로 type 객체를 만들고 기록한다. 타입이 선언한 하위 객체도 함께 만든다. 실행
// 취소는 없애고 다시 실행은 같은 handle·이름·Outer로 되살린다. 목록에 넣는 것은 부르는 쪽이 같은
// Transaction에서 한다. 이름도 부르는 쪽이 정한다.
//
// 오류(검사하는 차례):
// - packages가 history와 다른 Registry를 쓰면 InvalidArgument.
// - 열린 Transaction이 없으면 NotFound, 적용 중이거나 편집이 열려 있으면 Busy.
// - outer의 조회 오류, 사라진 outer Destroyed, 열린 패키지 밖의 outer NotFound, 패키지 자신
//   InvalidArgument, 저장되지 않는 객체이거나 그 안이면 Unsupported.
// - slot.holder가 같은 패키지의 살아 있는 객체가 아니거나 slot.field가 그 타입의 필드가 아니면
//   InvalidArgument.
// - 읽기 전용이거나 저장할 수 없는 패키지 PermissionDenied, 레벨 패키지 Unsupported.
// - 등록되지 않은 type의 조회 오류. 에셋·Actor·Component·Level(파생 포함)과 저장하지 않는 클래스는
//   Unsupported.
// - 빈 name InvalidArgument, 이미 쓰는 이름 AlreadyExists.
// - 기록 자리 확보, 만들기, 기록의 오류(만든 객체는 버린다).
//
// 사용 예(글꼴에 보조 typeface 더하기):
//   const AssetSubobjectSlot slot{font, CompositeFontFieldId};
//   auto made = NewAssetSubobjectRecorded<FontSubTypeface>(history, packages, font, name, slot);
//   if (!made) { return Result<void>::Failure(made.Error()); }
//   // 같은 Transaction에서 made.Value()를 목록에 넣는다.
ROCKS_EDITORBACKEND_API Result<ObjectHandle>
NewAssetSubobjectRecorded(TransactionHistory& history, EditorPackageSet& packages,
                          ObjectHandle outer, TypeId type, StringView name,
                          const AssetSubobjectSlot& slot) noexcept;

template <class T>
Result<ObjectHandle> NewAssetSubobjectRecorded(TransactionHistory& history,
                                               EditorPackageSet& packages, ObjectHandle outer,
                                               StringView name,
                                               const AssetSubobjectSlot& slot) noexcept {
    return NewAssetSubobjectRecorded(history, packages, outer, ObjectTypeIdOf<T>(), name, slot);
}

// source와 그 안의 객체를 같은 Outer 아래 name으로 복제하고 기록한다. 사본 안끼리의 참조는 사본을,
// 밖을 가리키는 참조는 소스와 같은 대상을 가리킨다. DuplicateTransient 필드와 저장하지 않는 안쪽
// 객체는 옮기지 않는다. 목록에 넣는 것은 부르는 쪽이 같은 Transaction에서 한다.
//
// 오류:
// - NewAssetSubobjectRecorded의 Registry·기록부·자리·패키지·이름 오류(자리 검사의 outer는 source의
//   Outer다).
// - 대표 에셋, 패키지, 안에 Actor·Component·Level이 있는 객체, 저장하지 않는 객체 Unsupported.
// - 저장, 만들기, 기록의 오류(만든 사본은 버린다).
//
// 사용 예(목록 원소 복제):
//   auto copy = DuplicateAssetSubobjectRecorded(history, packages, source, "HealModifier_1", slot);
//   if (!copy) { return Result<void>::Failure(copy.Error()); }
//   // 같은 Transaction에서 copy.Value()를 목록에 넣는다.
ROCKS_EDITORBACKEND_API Result<ObjectHandle>
DuplicateAssetSubobjectRecorded(TransactionHistory& history, EditorPackageSet& packages,
                                ObjectHandle source, StringView name,
                                const AssetSubobjectSlot& slot) noexcept;

// objects와 그 안의 객체를 지우고 기록한다. 실행 취소는 같은 handle·이름·값으로 되살린다. 여러
// 패키지의 객체를 함께 줘도 된다.
//
// 지울 객체를 가리키는 강한 참조를 같은 Transaction에서 먼저 뺀다. 지우기는 Transaction의 마지막에
// 둔다. 그래야 되살리지 못할 때 실행 취소가 아무것도 쓰기 전에 멈춘다. 약한 참조와 Soft 참조는
// 남아 있어도 된다. 열지 않은 패키지가 파일에서 가리키는 것은 알 수 없다.
//
// 오류:
// - NewAssetSubobjectRecorded의 Registry·기록부·자리·패키지 오류(객체마다. 자리 검사의 outer는 그
//   객체의 Outer다).
// - 빈 목록, 같은 객체 둘, 한 객체가 다른 객체 안이면 InvalidArgument.
// - 대표 에셋, 패키지, 타입이 선언한 하위 객체, 안에 Actor·Component·Level이 있는 객체 Unsupported.
// - 객체를 빌리고 있어 회수할 수 없는 때 Busy.
// - 지울 객체 밖에서 그 안을 강한 참조로 가리키면(함께 지우는 다른 객체의 참조도) Warning과
//   Unsupported.
// - 스냅샷, 지우기, 기록의 오류(지운 것은 되살린다).
//
// 사용 예(보조 typeface 지우기):
//   // 같은 Transaction에서 목록에서 먼저 뺀다.
//   const AssetSubobjectRemoval removed[] = {{typeface, {font, CompositeFontFieldId}}};
//   auto done = DestroyAssetSubobjectsRecorded(history, packages, removed);
ROCKS_EDITORBACKEND_API Result<void>
DestroyAssetSubobjectsRecorded(TransactionHistory& history, EditorPackageSet& packages,
                               Span<const AssetSubobjectRemoval> objects) noexcept;

} // namespace rocks::editor
