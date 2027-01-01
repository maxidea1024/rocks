#include <NetReplication/NetTrafficLog.h>

#include <NetBase/NetMemory.h>

namespace rocks::net {

NetTrafficLog::NetTrafficLog() noexcept : records_(NetAllocator()), fields_(NetAllocator()) {
}

void NetTrafficLog::SetOn(bool isOn) noexcept {
    isOn_ = isOn;
    if (!isOn) {
        Clear();
        records_.Empty();
        fields_.Empty();
    }
}

void NetTrafficLog::AddField(uint32 schema, uint32 field, usize bits) noexcept {
    // 적지 못하면 그 bit는 레코드 머리의 것으로 남는다.
    if (isOn_ && !fields_.TryPushBack(Field{
                     .schema = schema,
                     .field = field,
                     .bits = static_cast<uint32>(bits),
                 })) {
        isIncomplete_ = true;
    }
}

void NetTrafficLog::DropFields(usize first) noexcept {
    const usize kept = first > committedFields_ ? first : committedFields_;
    if (kept < fields_.Size()) {
        (void)fields_.TryResize(kept);
    }
}

void NetTrafficLog::Commit(const Record& record, usize fieldsEnd) noexcept {
    if (!isOn_) {
        return;
    }

    // 적지 못한 레코드의 필드도 지나간다. 다음 레코드의 것으로 세이지 않는다.
    if (!records_.TryPushBack(
            Sent{.record = record, .fieldsBegin = committedFields_, .fieldsEnd = fieldsEnd})) {
        isIncomplete_ = true;
    }

    committedFields_ = fieldsEnd;
}

void NetTrafficLog::Clear() noexcept {
    records_.Clear();
    fields_.Clear();
    committedFields_ = 0;
    isIncomplete_ = false;
}

} // namespace rocks::net
