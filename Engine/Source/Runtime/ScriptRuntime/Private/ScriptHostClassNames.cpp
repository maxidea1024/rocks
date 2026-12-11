#include <ScriptRuntime/ScriptHost.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>

// host 클래스 이름 표다(Docs/Design/ScriptRuntime/23-EI5g.ko.md 27.7절 g4a-D1·D2·D5): VM
// `Class<T>` 값은 이 표의 이름 번호(1부터, 0은 null)이고 엔진 값은 클래스 TypeId(ClassRef)다. 표는
// runtime 수명 동안 늘기만 한다(번호 재사용은 쥔 값의 뜻을 바꾼다).
namespace rocks {

namespace {

constexpr LogCategory LogScriptHostClassNames{"ScriptHost"};
// 클래스 이름 번호의 상한이다(Tag 범위 앞까지 — 18장 a-D1의 [1, 2^32)).
constexpr uint64 MaxClassNameNumber = ScriptTagNumberBase - 1;
// `Class<T>?`의 slot 수다([있음, 번호] — `Class<T>`는 [번호] 하나).
constexpr uint32 OptionalClassSlots = 2;

} // namespace

Result<void> ScriptHost::ClassSlotsOf(TypeId type, uint32 count, uint64* slots) noexcept {
    for (uint32 slot = 0; slot < count; ++slot) {
        slots[slot] = 0;
    }

    if (type == TypeId{}) {
        return Result<void>::Success();
    }

    uint64 number = 0;
    if (const uint32* found = classNumbers_.Find(type); found != nullptr) {
        number = uint64(*found) + 1;
    } else {
        if (classNames_.Size() >= MaxClassNameNumber) {
            Log::Error(LogScriptHostClassNames,
                       "The script class name table is full ({Count} classes); the class value "
                       "cannot be given to scripts",
                       classNames_.Size());
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (!classNames_.TryPushBack(type)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const uint32 index = static_cast<uint32>(classNames_.Size() - 1);
        if (auto inserted = classNumbers_.InsertOrAssign(type, index); !inserted) {
            static_cast<void>(classNames_.TryPopBack());
            return Result<void>::Failure(inserted.Error());
        }

        number = uint64(index) + 1;
    }

    if (count == OptionalClassSlots) {
        slots[0] = 1;
    }

    slots[count - 1] = number;
    return Result<void>::Success();
}

bool ScriptHost::ClassOfSlots(const uint64* slots, uint32 count, StringView member,
                              TypeId& out) const noexcept {
    const uint64 number = slots[count - 1];
    // `Class<T>?`의 있음 표지는 값이 null이 아님과 같다(g4a-D2 — [1, 0]은 VM이 만들 수 없다).
    if (count == OptionalClassSlots && (slots[0] > 1 || (slots[0] == 1) != (number != 0))) {
        Log::Error(LogScriptHostClassNames,
                   "Script Class value [{Present}, {Number}] of {Member} is not a value the VM "
                   "makes",
                   slots[0], number, member);
        return false;
    }

    if (number > classNames_.Size()) {
        Log::Error(LogScriptHostClassNames,
                   "Script Class value {Number} of {Member} is not in the class name table "
                   "({Count} classes)",
                   number, member, classNames_.Size());
        return false;
    }

    out = number == 0 ? TypeId{} : classNames_[static_cast<usize>(number - 1)];
    return true;
}

bool ScriptHost::AppendClassName(uint64 value, StringBuilderBase& out) noexcept {
    if (value == 0 || value > classNames_.Size()) {
        return false;
    }

    auto lease = registry_->Types().Acquire(classNames_[static_cast<usize>(value - 1)]);
    if (!lease) {
        return false; // 표에 든 뒤 등록이 풀린 클래스
    }

    const TypeSchema& schema = lease.Value().Schema();
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    out.Append(StringView(name.Data(), name.Size()));
    return true;
}

} // namespace rocks
