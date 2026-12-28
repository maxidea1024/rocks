#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"

#include <Base/NumericLimits.h>
#include <ControlRig/RigTextMatch.generated.h>
#include <ControlRig/RigTextMatch.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Platform/Memory.h>

// 이름의 글을 잇고 자르고 찾는 노드다(Docs/Design/ControlRig 10.7절).
namespace rocks::rig_nodes {

namespace {

using Type = RigValueType;

constexpr uint32 MaxNameInputs = 3;
constexpr uint32 MaxNumberInputs = 2;
constexpr uint32 MaxNameResults = 2;

// 기억한 결과를 쓰지 못할 때 명령으로 세는 양이다. 이름 풀의 잠금을 몇 번 지난다.
constexpr uint64 NameWorkCost = 64;

constexpr RigNodePin NamePin = RigInputPin("Name", Type::Name);
constexpr RigNodePin ResultNamePin = RigOutputPin("Result", Type::Name);

constexpr RigNodePin ConcatPins[] = {RigInputPin("A", Type::Name), RigInputPin("B", Type::Name),
                                     ResultNamePin};
constexpr RigNodePin AppendPins[] = {NamePin, RigInputPin("Number", Type::Int),
                                     RigInputPin("Digits", Type::Int, 1), ResultNamePin};
constexpr RigNodePin ReplacePins[] = {NamePin, RigInputPin("Old", Type::Name),
                                      RigInputPin("New", Type::Name),
                                      RigEnumPin("Match", RigTextMatch::Anywhere), ResultNamePin};
constexpr RigNodePin TruncatePins[] = {
    NamePin, RigInputPin("Count", Type::Int, 1),
    Labeled(RigInputPin("FromEnd", Type::Bool, true), "From End"), ResultNamePin,
    RigOutputPin("Removed", Type::Name)};
constexpr RigNodePin TestPins[] = {NamePin, RigInputPin("Text", Type::Name),
                                   RigOutputPin("Result", Type::Bool)};
constexpr RigNodePin EmptyPins[] = {NamePin, RigOutputPin("Result", Type::Bool)};
constexpr RigNodePin SuffixPins[] = {NamePin, RigOutputPin("Number", Type::Int),
                                     RigOutputPin("Found", Type::Bool)};

// 입력 핀의 값이다. 이름과 수를 나눠 핀의 차례로 담는다. 참·거짓과 열거형은 수다.
struct NameInputs {
    Name names[MaxNameInputs];
    int32 numbers[MaxNumberInputs];
};

struct NameResults {
    Name names[MaxNameResults];
    int32 number;
    bool isTrue;
};

// 앞의 입력과 그 결과다. 이름 풀의 잠금을 지나지 않으려고 기억한다.
struct NameMemory {
    NameInputs inputs;
    NameResults results;
    bool isKnown;
};

bool IsSame(const NameInputs& left, const NameInputs& right) noexcept {
    bool isSame = true;
    for (uint32 index = 0; index < MaxNameInputs; ++index) {
        isSame = isSame && left.names[index] == right.names[index];
    }

    for (uint32 index = 0; index < MaxNumberInputs; ++index) {
        isSame = isSame && left.numbers[index] == right.numbers[index];
    }

    return isSame;
}

// 결과의 글을 모으는 자리다. 이름의 한도를 넘으면 한 바이트만 더 담아 두고, 그러면 이름을 만들 때
// LimitExceeded가 된다.
class NameText {
public:
    void Append(StringView text) noexcept {
        const usize count = math::Min(text.ByteCount(), sizeof(bytes_) - size_);
        if (count != 0) {
            platform::MemoryCopy(bytes_ + size_, text.Data(), count);
            size_ += count;
        }
    }

    StringView View() const noexcept {
        return StringView(bytes_, size_);
    }

private:
    char bytes_[RigNodeContext::MaxNameBytes + 1];
    usize size_ = 0;
};

// 노드의 계산이다. 거짓이면 오류를 알렸고 결과를 기억하지 않는다.
struct NameWork {
    RigNodeContext& context;
    const NameInputs& given;
    // given.names의 글이다.
    const StringView* texts;
    NameResults& results;

    bool Make(StringView text, uint32 index = 0) const noexcept {
        results.names[index] = context.MakeName(text);
        return text.IsEmpty() || !results.names[index].IsNone();
    }

    // 입력의 이름을 그대로 낸다. 노드가 만들 수 있는 길이보다 긴 이름도 지나간다.
    bool Keep(uint32 input, uint32 index = 0) const noexcept {
        results.names[index] = given.names[input];
        return true;
    }
};

using NameWorkFn = bool (*)(const NameWork& work) noexcept;

template <NameWorkFn Work>
void EvaluateName(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    NameInputs given = {};
    uint32 nameCount = 0;
    uint32 numberCount = 0;
    for (const RigValueView& input : inputs) {
        if (input.Type() == Type::Name) {
            given.names[nameCount++] = input.Get<Name>();
        } else {
            given.numbers[numberCount++] =
                input.Type() == Type::Bool ? (input.Get<bool>() ? 1 : 0) : input.Get<int32>();
        }
    }

    NameResults results = {};
    NameMemory* const memory = context.Cache<NameMemory>();
    if (memory != nullptr && memory->isKnown && IsSame(memory->inputs, given)) {
        results = memory->results;
    } else {
        if (!context.Spend(NameWorkCost)) {
            return;
        }

        // 쓰지 않는 입력은 빈 이름이라 풀에 가지 않는다.
        const Result<NameLease> leases[MaxNameInputs] = {context.NameText(given.names[0]),
                                                         context.NameText(given.names[1]),
                                                         context.NameText(given.names[2])};
        StringView texts[MaxNameInputs];
        for (uint32 index = 0; index < nameCount; ++index) {
            if (!leases[index]) {
                context.Fail(RigNodeError::InvalidValue);
                return;
            }

            texts[index] = leases[index].Value().View();
        }

        const bool isDone = Work(NameWork{context, given, texts, results});
        if (isDone && memory != nullptr) {
            *memory = NameMemory{given, results, true};
        }
    }

    uint32 nextName = 0;
    for (const RigValueSlot& output : outputs) {
        if (output.Type() == Type::Name) {
            output.Get<Name>() = results.names[nextName++];
        } else if (output.Type() == Type::Bool) {
            output.Get<bool>() = results.isTrue;
        } else {
            output.Get<int32>() = results.number;
        }
    }
}

bool Concat(const NameWork& work) noexcept {
    if (work.texts[0].IsEmpty() || work.texts[1].IsEmpty()) {
        return work.Keep(work.texts[0].IsEmpty() ? 1 : 0);
    }

    NameText text;
    text.Append(work.texts[0]);
    text.Append(work.texts[1]);
    return work.Make(text.View());
}

bool AppendNumber(const NameWork& work) noexcept {
    const int64 number = work.given.numbers[0];
    const int32 digits = math::Clamp(work.given.numbers[1], 0, 10);
    char shown[16];
    uint32 first = sizeof(shown);
    for (int64 rest = number < 0 ? -number : number;
         rest != 0 || first == sizeof(shown) || static_cast<int32>(sizeof(shown) - first) < digits;
         rest /= 10) {
        shown[--first] = static_cast<char>('0' + rest % 10);
    }

    if (number < 0) {
        shown[--first] = '-';
    }

    NameText text;
    text.Append(work.texts[0]);
    text.Append(StringView(shown + first, sizeof(shown) - first));
    return work.Make(text.View());
}

bool Replace(const NameWork& work) noexcept {
    const StringView old = work.texts[1];
    const auto match = static_cast<RigTextMatch>(work.given.numbers[0]);
    StringView rest = work.texts[0];
    const bool isFound = !old.IsEmpty() && (match == RigTextMatch::End     ? rest.EndsWith(old)
                                            : match == RigTextMatch::Start ? rest.StartsWith(old)
                                                                           : rest.Contains(old));
    if (!isFound) {
        return work.Keep(0);
    }

    NameText text;
    if (match == RigTextMatch::End) {
        text.Append(rest.SliceBytes(0, rest.ByteCount() - old.ByteCount()));
        text.Append(work.texts[2]);
        return work.Make(text.View());
    }

    // 찾은 것마다 그 앞까지 옮기고 새 글을 넣는다. 넣은 글에서는 다시 찾지 않는다.
    bool isOpen = true;
    while (isOpen) {
        const usize found = rest.Find(old);
        const bool isUsed =
            found != StringView::NotFound && (match == RigTextMatch::Anywhere || found == 0);
        if (!isUsed) {
            break;
        }

        text.Append(rest.SliceBytes(0, found));
        text.Append(work.texts[2]);
        const usize next = found + old.ByteCount();
        rest = rest.SliceBytes(next, rest.ByteCount() - next);
        isOpen = match == RigTextMatch::Anywhere;
    }

    text.Append(rest);
    return work.Make(text.View());
}

// UTF-8의 코드 포인트가 시작하는 바이트인지다.
bool IsCharacterStart(char byte) noexcept {
    return (static_cast<uint8>(byte) & 0xC0) != 0x80;
}

// 떼어 낸 글이다. "_7"처럼 이름이 될 수 없는 글이면 오류가 아니라 빈 이름이다. 그것은 버리는
// 쪽이고, 남은 이름은 온전하다.
bool MakeRemoved(const NameWork& work, StringView removed) noexcept {
    const auto made = work.context.TryMakeName(removed);
    const bool isNotName = !made && made.Error() == ErrorCode::InvalidArgument;
    return isNotName || work.Make(removed, 1);
}

bool Truncate(const NameWork& work) noexcept {
    const StringView text = work.texts[0];
    const bool isFromEnd = work.given.numbers[1] != 0;
    usize split = isFromEnd ? text.ByteCount() : 0;
    for (int32 left = work.given.numbers[0]; left > 0; --left) {
        if (split == (isFromEnd ? 0 : text.ByteCount())) {
            break;
        }

        do {
            split = isFromEnd ? split - 1 : split + 1;
        } while (split != 0 && split != text.ByteCount() && !IsCharacterStart(text.Data()[split]));
    }

    if (split == (isFromEnd ? text.ByteCount() : 0)) {
        return work.Keep(0);
    }

    const StringView front = text.SliceBytes(0, split);
    const StringView back = text.SliceBytes(split, text.ByteCount() - split);
    const bool isKept = work.Make(isFromEnd ? front : back, 0);
    return MakeRemoved(work, isFromEnd ? back : front) && isKept;
}

template <RigTextMatch Match>
bool Test(const NameWork& work) noexcept {
    const StringView text = work.texts[0];
    const StringView wanted = work.texts[1];
    work.results.isTrue =
        wanted.IsEmpty() || (Match == RigTextMatch::Start ? text.StartsWith(wanted)
                             : Match == RigTextMatch::End ? text.EndsWith(wanted)
                                                          : text.Contains(wanted));
    return true;
}

bool NumberSuffix(const NameWork& work) noexcept {
    const StringView text = work.texts[0];
    int64 number = 0;
    int64 place = 1;
    usize first = text.ByteCount();
    while (first > 0 && text.Data()[first - 1] >= '0' && text.Data()[first - 1] <= '9') {
        const int64 digit = text.Data()[--first] - '0';
        // 넘친 뒤에도 앞의 0은 더 읽을 수 있다. place는 10의 10승에서 멈춰 넘치지 않는다.
        number = math::Min(number + digit * place, int64{NumericLimits<int32>::Max()} + 1);
        place = place < 10'000'000'000 ? place * 10 : place;
    }

    const bool isFound = first != text.ByteCount() && number <= NumericLimits<int32>::Max();
    work.results.isTrue = isFound;
    work.results.number = isFound ? static_cast<int32>(number) : 0;
    return true;
}

void EvaluateIsEmpty(RigNodeContext&, const void*, Inputs inputs, Outputs outputs) noexcept {
    outputs[0].Get<bool>() = inputs[0].Get<Name>().IsNone();
}

constexpr StringView Category = "Name";

template <NameWorkFn Work>
constexpr RigNodeType NameNode(StringView key, StringView displayName, Span<const RigNodePin> pins,
                               StringView keywords, StringView tooltip) noexcept {
    RigNodeType type =
        PureNode(key, displayName, Category, pins, &EvaluateName<Work>, keywords, tooltip);
    type.stateSize = sizeof(NameMemory);
    type.stateAlign = alignof(NameMemory);
    type.stateUse = RigStateUse::Cache;
    return type;
}

constexpr RigNodeType Nodes[] = {
    NameNode<&Concat>("Rig.Name.Concat", "Concat Names", ConcatPins, "Join Append String Add +",
                      "Returns the text of A followed by the text of B."),
    NameNode<&AppendNumber>("Rig.Name.AppendNumber", "Append Number", AppendPins,
                            "Int To Name String Index Suffix",
                            "Adds a number to the end of the name. Digits is the smallest number "
                            "of digits, so finger, 3 and 2 give finger03."),
    NameNode<&Replace>("Rig.Name.Replace", "Replace In Name", ReplacePins,
                       "String Search Substitute Left Right",
                       "Replaces the text Old by New. Upper and lower case letters are the same. "
                       "Match chooses whether to look anywhere, only at the start, or only at the "
                       "end."),
    NameNode<&Truncate>("Rig.Name.Truncate", "Truncate Name", TruncatePins,
                        "String Chop Left Right Trim Remove",
                        "Removes Count characters from the end or from the start."),
    NameNode<&Test<RigTextMatch::Start>>("Rig.Name.StartsWith", "Name Starts With", TestPins,
                                         "String Prefix",
                                         "Returns true when the name starts with the text. Upper "
                                         "and lower case letters are the same."),
    NameNode<&Test<RigTextMatch::End>>("Rig.Name.EndsWith", "Name Ends With", TestPins,
                                       "String Suffix",
                                       "Returns true when the name ends with the text. Upper and "
                                       "lower case letters are the same."),
    NameNode<&Test<RigTextMatch::Anywhere>>("Rig.Name.Contains", "Name Contains", TestPins,
                                            "String Find Search",
                                            "Returns true when the text is in the name. Upper and "
                                            "lower case letters are the same."),
    PureNode("Rig.Name.IsEmpty", "Is Name Empty", Category, EmptyPins, &EvaluateIsEmpty,
             "None Valid String", "Returns true when the name is empty."),
    NameNode<&NumberSuffix>("Rig.Name.NumberSuffix", "Get Number Suffix", SuffixPins,
                            "Name To Int String Parse Index",
                            "Returns the number at the end of the name. Found is false when the "
                            "name does not end with a number."),
};

} // namespace

Span<const RigNodeType> NameNodes() noexcept {
    return Nodes;
}

} // namespace rocks::rig_nodes
