#include <ScriptRuntime/ScriptHost.h>

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmBuffer.h>
#include <Tags/TagDictionary.h>

// 내장 Tag 공급자다(Docs/Design/ScriptRuntime/18-EI5a.ko.md 22절 a-D1·a-D2·a-D5): `Tag(...)`
// 리터럴, `Tag.Find`, `TagSet`의 `Has`·`HasAny`·`HasAll`·`Add`·`Remove`, 이름 번호 표기
// (`AppendName`). 값은 runtime에 묶인 태그 사전의 번호다(Tag = ScriptTagNumberBase + TagId,
// TagSet = 명시 태그 번호의 오름차순 버퍼, 빈 집합은 null).
namespace rocks {

namespace {

constexpr uint8 TagScalarBank = static_cast<uint8>(sparks::BytecodeBank::Scalar);
constexpr StringView NoTagDictionaryReason = "no tag dictionary is bound to the script runtime";

// 내장 host 언어 함수다(값 번호 = 이 순서).
enum class TagFunction : uint64 {
    Find,
    Has,
    HasAny,
    HasAll,
    Add,
    Remove
};

struct TagFunctionShape {
    StringView name;
    StringView descriptor;
};

// 이름·서술자(SparksVm 6a절 — `n` Tag, `?<n>` `Tag?`, `zb1` TagSet). TagFunction 순서다.
constexpr TagFunctionShape TagFunctionShapes[] = {
    {"Tag.Find", "s>?<n>"},         {"TagSet.Has", "zb1,n>b"},    {"TagSet.HasAny", "zb1,zb1>b"},
    {"TagSet.HasAll", "zb1,zb1>b"}, {"TagSet.Add", "zb1,n>void"}, {"TagSet.Remove", "zb1,n>void"},
};

const tags::TagDictionary* TagDictionaryOf(void* context) noexcept {
    return static_cast<const ScriptHost*>(context)->TagDictionary();
}

uint64 TagNumber(tags::TagId tag) noexcept {
    return ScriptTagNumberBase + tag.value;
}

// VM 번호의 TagId다(Tag 범위가 아니거나 사전에 없으면 0).
tags::TagId TagOfNumber(const tags::TagDictionary& dictionary, uint64 number) noexcept {
    if (number <= ScriptTagNumberBase ||
        number - ScriptTagNumberBase > NumericLimits<uint32>::Max()) {
        return tags::TagId{};
    }

    const tags::TagId tag{static_cast<uint32>(number - ScriptTagNumberBase)};
    return dictionary.Contains(tag) ? tag : tags::TagId{};
}

// 창의 TagSet 버퍼(null은 빈 집합)의 명시 태그 번호다. 종류가 다르거나 원소가 정규형(오름차순)이
// 아니거나 사전 밖 번호면 거짓이다(계약 위반 — 다른 사전의 값).
bool ReadTagSet(const tags::TagDictionary& dictionary, const sparks::VmBuffer* buffer,
                Span<const uint64>& out) noexcept {
    if (buffer != nullptr && buffer->kind != sparks::VmBufferKind::TagSet) {
        return false;
    }

    out = sparks::VmTagSetTags(buffer);
    for (usize index = 0; index < out.Size(); ++index) {
        if (!TagOfNumber(dictionary, out[index]).IsValid() ||
            (index > 0 && out[index] <= out[index - 1])) {
            return false;
        }
    }

    return true;
}

// number 이상인 첫 원소 위치다(이진 탐색).
usize LowerBound(Span<const uint64> tags, uint64 number) noexcept {
    usize low = 0;
    usize high = tags.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (tags[middle] < number) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

// 집합이 tag를 갖는지다(UE HasTag — 명시 태그가 tag이거나 그 하위 태그). 하위 태그는 부모 바로 뒤
// 번호에 이어지므로(TagDictionary 4절) tag 이상인 첫 명시 태그 하나만 보면 된다.
bool TagSetHas(const tags::TagDictionary& dictionary, Span<const uint64> tags,
               tags::TagId tag) noexcept {
    const usize at = LowerBound(tags, TagNumber(tag));
    return at < tags.Size() && dictionary.Matches(TagOfNumber(dictionary, tags[at]), tag);
}

Result<ScriptLiteralValue> BindTagLiteral(void* context, const ScriptLiteralRequest& request,
                                          StringBuilderBase& reason) noexcept {
    using Out = Result<ScriptLiteralValue>;
    const tags::TagDictionary* dictionary = TagDictionaryOf(context);
    if (dictionary == nullptr) {
        reason.Append(NoTagDictionaryReason);
        return Out::Failure(ErrorCode::WrongContext);
    }

    if (!request.namedArguments.IsEmpty()) {
        reason.Append("a tag literal takes no named arguments");
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // redirect(옛 이름)는 새 이름의 번호다(22절 a-D1).
    const tags::TagId tag = dictionary->Find(request.text);
    if (!tag.IsValid()) {
        reason.AppendFormat("unknown tag '{}' (not in the tag dictionary)", request.text);
        return Out::Failure(ErrorCode::NotFound);
    }

    ScriptLiteralValue value;
    value.value = TagNumber(tag);
    value.bank = TagScalarBank;
    value.slots = 1;
    return Out::Success(value);
}

sparks::VmFaultKind MakeTagLiteral(void*, uint64 value, sparks::VmHostCall& call) noexcept {
    if (call.Scalars().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation;
    }

    call.Scalars()[0] = value;
    return sparks::VmFaultKind::None;
}

Result<uint64> BindTagFunction(void* context, StringView name, StringView descriptor, TypeId,
                               StringBuilderBase& reason) noexcept {
    for (uint64 index = 0; index < sizeof(TagFunctionShapes) / sizeof(TagFunctionShapes[0]);
         ++index) {
        const TagFunctionShape& shape = TagFunctionShapes[index];
        if (shape.name != name) {
            continue;
        }

        if (shape.descriptor != descriptor) {
            reason.AppendFormat("descriptor '{}' does not match the host signature '{}'",
                                descriptor, shape.descriptor);
            return Result<uint64>::Failure(ErrorCode::InvalidArgument);
        }

        if (TagDictionaryOf(context) == nullptr) {
            reason.Append(NoTagDictionaryReason);
            return Result<uint64>::Failure(ErrorCode::WrongContext);
        }

        return Result<uint64>::Success(index);
    }

    reason.Append("no built-in tag function has this name");
    return Result<uint64>::Failure(ErrorCode::NotFound);
}

// tags에 number를 넣거나(add) 빼서(remove) 수신자 창 0번에 새 집합을 둔다. 바뀌지 않으면 수신자를
// 그대로 둔다. 비면 null이다.
sparks::VmFaultKind ChangeTagSet(const ScriptHost& host, sparks::VmHostCall& call,
                                 Span<const uint64> tags, uint64 number, bool add) noexcept {
    const usize at = LowerBound(tags, number);
    const bool present = at < tags.Size() && tags[at] == number;
    if (present == add) {
        return sparks::VmFaultKind::None;
    }

    if (!add && tags.Size() == 1) {
        return call.PutBuffer(0, nullptr) ? sparks::VmFaultKind::None
                                          : sparks::VmFaultKind::ContractViolation;
    }

    Array<uint64> changed(host.GetAllocator());
    if (auto reserved = changed.TryReserve(tags.Size() + 1); !reserved) {
        call.Fail(reserved.Error());
        return sparks::VmFaultKind::None;
    }

    for (usize index = 0; index < tags.Size(); ++index) {
        if (index == at && add) {
            static_cast<void>(changed.TryPushBack(number)); // 자리를 잡았다
        }

        if (index != at || add) {
            static_cast<void>(changed.TryPushBack(tags[index]));
        }
    }

    if (add && at == tags.Size()) {
        static_cast<void>(changed.TryPushBack(number));
    }

    auto made = call.Execution().NewTagSet(changed.View());
    if (!made) {
        // 정규형은 위에서 지켰으므로 할당 실패·상한뿐이다.
        if (made.Error() == ErrorCode::OutOfMemory) {
            call.Fail(made.Error());
            return sparks::VmFaultKind::None;
        }

        return sparks::VmFaultKind::BudgetExceeded;
    }

    return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                           : sparks::VmFaultKind::ContractViolation;
}

sparks::VmFaultKind CallTagFunction(void* context, uint64 value,
                                    sparks::VmHostCall& call) noexcept {
    const ScriptHost& host = *static_cast<const ScriptHost*>(context);
    const tags::TagDictionary* dictionary = host.TagDictionary();
    if (dictionary == nullptr) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 있었다 — 계약 위반
    }

    const auto function = static_cast<TagFunction>(value);
    if (function == TagFunction::Find) {
        // `Tag.Find(s): Tag?` — 없거나 이름 규칙에 맞지 않으면 없음(fault가 아니다, SL 3.5절).
        if (call.Buffers().Size() < 1 || call.Scalars().Size() < 2) {
            return sparks::VmFaultKind::ContractViolation;
        }

        const tags::TagId tag = dictionary->Find(sparks::VmStringOf(call.Buffers()[0]));
        call.Scalars()[0] = tag.IsValid() ? 1 : 0;
        call.Scalars()[1] = tag.IsValid() ? TagNumber(tag) : 0;
        return sparks::VmFaultKind::None;
    }

    Span<const uint64> tags;
    if (call.Buffers().Size() < 1 || !ReadTagSet(*dictionary, call.Buffers()[0], tags)) {
        return sparks::VmFaultKind::ContractViolation;
    }

    if (function == TagFunction::HasAny || function == TagFunction::HasAll) {
        Span<const uint64> other;
        if (call.Buffers().Size() < 2 || call.Scalars().Size() < 1 ||
            !ReadTagSet(*dictionary, call.Buffers()[1], other)) {
            return sparks::VmFaultKind::ContractViolation;
        }

        // 빈 other는 HasAny false·HasAll true다(UE와 같다).
        const bool all = function == TagFunction::HasAll;
        bool result = all;
        for (const uint64 number : other) {
            if (TagSetHas(*dictionary, tags, TagOfNumber(*dictionary, number)) != all) {
                result = !all;
                break;
            }
        }

        call.Scalars()[0] = result ? 1 : 0;
        return sparks::VmFaultKind::None;
    }

    if (call.Scalars().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation;
    }

    const tags::TagId tag = TagOfNumber(*dictionary, call.Scalars()[0]);
    if (!tag.IsValid()) {
        return sparks::VmFaultKind::ContractViolation; // 다른 사전·0 — 계약 위반
    }

    switch (function) {
    case TagFunction::Has:
        call.Scalars()[0] = TagSetHas(*dictionary, tags, tag) ? 1 : 0;
        return sparks::VmFaultKind::None;
    case TagFunction::Add:
    case TagFunction::Remove:
        return ChangeTagSet(host, call, tags, TagNumber(tag), function == TagFunction::Add);
    default:
        return sparks::VmFaultKind::ContractViolation;
    }
}

} // namespace

bool ScriptHost::BuiltinLiteral(StringView kind, ScriptLiteralBind& bind,
                                ScriptLiteralMake& make) noexcept {
    if (kind == "Text") {
        bind = &ScriptHost::BindLocLiteral;
        make = &ScriptHost::MakeLocLiteral;
        return true;
    }

    if (kind != "Tag") {
        return false;
    }

    bind = &BindTagLiteral;
    make = &MakeTagLiteral;
    return true;
}

bool ScriptHost::BuiltinLanguageFunction(StringView name, ScriptLanguageBind& bind,
                                         ScriptLanguageCall& call) noexcept {
    if (IsTextFunction(name)) {
        bind = &ScriptHost::BindTextFunction;
        call = &ScriptHost::CallTextFunction;
        return true;
    }

    if (name == "LoadRequest.Progress") {
        bind = &ScriptHost::BindRequestProgress;
        call = &ScriptHost::CallRequestProgress;
        return true;
    }

    for (const TagFunctionShape& shape : TagFunctionShapes) {
        if (shape.name == name) {
            bind = &BindTagFunction;
            call = &CallTagFunction;
            return true;
        }
    }

    return false;
}

bool ScriptHost::AppendName(uint64 value, StringBuilderBase& out) noexcept {
    // [1, 2^32)는 클래스 이름 번호다(23장 27.7절 g4a-D5).
    if (value < ScriptTagNumberBase) {
        return AppendClassName(value, out);
    }

    if (tags_ == nullptr) {
        return false;
    }

    const tags::TagId tag = TagOfNumber(*tags_, value);
    if (!tag.IsValid()) {
        return false; // 사전 밖 번호
    }

    out.Append(tags_->Name(tag));
    return true;
}

} // namespace rocks
