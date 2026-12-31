#include "AttributeValues.h"
#include "CompilationChecker.h"
#include "TypeChecker.h"

// 복제할 값의 모양과 상한이다(Docs/Design/ScriptRuntime 56장 7b-D3·D4 — S1002·S1012). 크기는 엔진의
// 복제 schema(GameNetworking 6.12절, NetSchemaBuilder)와 같은 식으로 센다. SparksNetLimitTests가 두
// 식을 대조한다. 컴파일러가 모르는 값은 0으로 세므로, 여기서 넘으면 엔진도 거부한다.

namespace rocks::sparks::detail {

namespace {

constexpr uint64 MaxContainerBits = 16 * 1024;
// 표준 복제 컨테이너(SL 14.5절)의 기록 하나와 필드 전체다.
constexpr uint64 MaxNetElementBits = 16 * 1024;
constexpr uint64 MaxNetFieldBits = 2 * 1024 * 1024;
constexpr uint64 ElementIdBits = 40;
constexpr uint32 MinRemovedCount = 16; // 지운 키를 적어도 이만큼 함께 싣는다(NetTombstoneLimit)
constexpr usize MaxFields = 256;
constexpr usize MaxRpcs = 256;
// RPC 인자는 한 번 가고 마므로 필드보다 크다(GameNetworking 8.17절).
constexpr uint64 MaxArgumentContainerBits = 512 * 1024;
constexpr usize MaxGroups = 8;
constexpr uint32 DefaultCount = 64;
constexpr uint32 DefaultTextBytes = 1024;
constexpr uint32 SoftPathBytes = 1024;
constexpr uint64 ObjectBits = 56;
constexpr uint64 IdentityBits = 154; // 클래스·에셋: 번호와 128 bit ID를 함께 싣는 크기
constexpr uint64 StepBits = 64;      // 범위 없이 정밀도만 있는 실수
constexpr uint32 BitsPerByte = 8;
constexpr uint32 VarIntGroupBits = 7;
// 더하고 곱하는 동안 넘치지 않게 멈추는 크기다. 상한보다 훨씬 크다.
constexpr uint64 BitsCeiling = uint64(1) << 40;

uint64 CappedBits(uint64 bits) noexcept {
    return bits < BitsCeiling ? bits : BitsCeiling;
}

// 0부터 maximum까지를 담는 bit 수다.
uint64 BitsForRange(uint64 maximum) noexcept {
    uint64 bits = 0;
    while (maximum != 0) {
        ++bits;
        maximum >>= 1;
    }

    return bits;
}

uint64 TextBits(uint32 bytes) noexcept {
    return BitsForRange(bytes) + uint64(bytes) * BitsPerByte;
}

// 정수는 byte 하나면 그대로, 아니면 7 bit 묶음마다 이어짐 bit를 붙여 싣는다.
uint64 IntegerBits(uint32 bits) noexcept {
    return bits <= BitsPerByte
               ? BitsPerByte
               : uint64((bits + VarIntGroupBits - 1) / VarIntGroupBits) * (VarIntGroupBits + 1);
}

// 기록 하나가 entry bit이고 count개까지 담는 표준 복제 컨테이너의 크기다.
uint64 NetFieldBits(uint64 entry, uint32 count) noexcept {
    return CappedBits(1 + BitsForRange(count) + entry * count +
                      BitsForRange(count < MinRemovedCount ? MinRemovedCount : count));
}

bool SameLiteral(StringView left, StringView right) noexcept {
    StringLiteralReader a(left);
    StringLiteralReader b(right);
    while (true) {
        uint8 x = 0;
        uint8 y = 0;
        const bool hasLeft = a.Next(x);
        if (hasLeft != b.Next(y) || x != y) {
            return false;
        }

        if (!hasLeft) {
            return true;
        }
    }
}

} // namespace

bool TypeChecker::IsNetKey(uint32 type) const noexcept {
    if (type == NoType || IsOptional(type)) {
        return false;
    }

    const NumericKind number = Numeric(type).kind;
    return type == boolType_ || type == stringType_ || number == NumericKind::Signed ||
           number == NumericKind::Unsigned || IsEnumType(type) || IsLanguage(type, "Soft") ||
           IsLanguage(type, "Class") || IsLanguage(type, "InputAction");
}

TypeChecker::NetValueFacts TypeChecker::NetFactsOf(uint32 type, uint32 count, uint32 textBytes,
                                                   bool predicted) noexcept {
    NetValueFacts facts;
    if (type == NoType) {
        return facts;
    }

    const uint32 value = NonOptional(type);
    const CollectionKind collection = CollectionOf(value).kind;
    if (collection == CollectionKind::None) {
        facts = NetPlainFacts(value, textBytes, predicted);
        // 참조는 null을 스스로 나타낸다. 그 밖의 `T?`는 값이 있는지 한 bit를 더 보낸다.
        facts.bits += IsOptional(type) && !IsNullableReference(value) ? 1 : 0;
        return facts;
    }

    auto block = [&](NetObstacle obstacle, uint32 culprit) noexcept {
        if (facts.obstacle == NetObstacle::None) {
            facts.obstacle = obstacle;
            facts.culprit = culprit;
        }
    };
    if (IsOptional(type)) {
        block(NetObstacle::OptionalContainer, type);
    }

    const uint32 parts = collection == CollectionKind::Map ? 2 : 1;
    uint64 entry = 0;
    for (uint32 index = 0; index < parts; ++index) {
        const uint32 part = Argument(value, index);
        if (part == NoType) {
            return facts; // 타입 인자의 오류는 이미 알렸다
        }

        const uint32 bare = NonOptional(part);
        if (IsCollection(bare) || (IsOptional(part) && !IsNullableReference(bare))) {
            block(NetObstacle::NestedContainer, part);
        } else if (index == 0 && collection != CollectionKind::List && !IsNetKey(part)) {
            block(NetObstacle::KeyType, part);
        }

        const NetValueFacts inner = NetFactsOf(part, DefaultCount, textBytes, predicted);
        if (inner.obstacle != NetObstacle::None) {
            block(inner.obstacle, inner.culprit);
        }

        facts.largest = inner.largest > facts.largest ? inner.largest : facts.largest;
        entry = CappedBits(entry + inner.bits);
    }

    // 표준 복제 컨테이너의 상한은 CheckNetCollectionLimits가 본다. 기록 하나의 크기만 돌려준다.
    if (CollectionOf(value).net) {
        facts.bits = entry + (collection == CollectionKind::List ? ElementIdBits : 0);
        return facts;
    }

    facts.bits = CappedBits(BitsForRange(count) + entry * count);
    facts.largest = facts.bits > facts.largest ? facts.bits : facts.largest;
    return facts;
}

bool TypeChecker::IsNullableReference(uint32 value) const noexcept {
    return IsReference(value) || IsLanguage(value, "Soft") || IsLanguage(value, "Class") ||
           IsLanguage(value, "Row") || IsLanguage(value, "InputAction");
}

TypeChecker::NetValueFacts TypeChecker::NetPlainFacts(uint32 value, uint32 textBytes,
                                                      bool predicted) noexcept {
    constexpr uint64 VectorComponentBits = 64;
    constexpr StringView Vectors[] = {"vec2", "vec3", "vec4"};
    const Compilation& c = compilation_;
    NetValueFacts facts;
    if (value == boolType_) {
        facts.bits = 1;
        return facts;
    }

    if (value == stringType_) {
        facts.bits = TextBits(textBytes);
        return facts;
    }

    const NumericInfo numeric = Numeric(value);
    if (numeric.kind != NumericKind::None) {
        facts.bits = numeric.kind == NumericKind::Float ? numeric.bits : IntegerBits(numeric.bits);
        return facts;
    }

    for (usize index = 0; index < sizeof(Vectors) / sizeof(Vectors[0]); ++index) {
        if (IsLanguage(value, Vectors[index])) {
            facts.bits = (index + 2) * VectorComponentBits;
            return facts;
        }
    }

    const uint32 symbol = SymbolOf(value);
    if (IsLanguage(value, "Soft")) {
        facts.bits = 1 + IdentityBits + TextBits(SoftPathBytes);
    } else if (IsLanguage(value, "Class")) {
        facts.bits = IdentityBits;
    } else if (IsObjectType(value)) {
        facts.bits = ObjectBits;
    } else if (IsEnumType(value) && symbol < firstCase_.Size()) {
        // case의 값은 서로 다르므로 값의 폭은 case 수보다 좁을 수 없다.
        uint64 cases = 0;
        for (uint32 at = firstCase_[symbol]; at != NoSymbol; at = nextCase_[at]) {
            ++cases;
        }

        facts.bits = cases == 0 ? 0 : BitsForRange(cases - 1);
    } else if (symbol != NoSymbol && c.symbols_[symbol].kind == SymbolKind::Struct) {
        facts = NetStructFacts(value, symbol, predicted);
    }

    return facts;
}

TypeChecker::NetValueFacts TypeChecker::NetMemberFacts(uint32 type,
                                                       const NetFieldAttribute& attribute,
                                                       bool predicted) noexcept {
    const auto pick = [](uint32 written, uint32 standard) noexcept {
        return written != 0 ? written : standard;
    };
    const uint32 value = type == NoType ? NoType : NonOptional(type);
    if (value == stringType_) {
        return NetFactsOf(type, 0, pick(attribute.maxCount, DefaultTextBytes), predicted);
    }

    NetValueFacts facts = NetFactsOf(type, pick(attribute.maxCount, DefaultCount),
                                     pick(attribute.maxElementBytes, DefaultTextBytes), predicted);
    const NumericInfo numeric = value == NoType ? NumericInfo{} : Numeric(value);
    if (numeric.kind == NumericKind::None) {
        return facts;
    }

    // 범위나 정밀도가 있는 숫자다. `T?`의 한 bit는 그대로 남긴다.
    uint64 bits = NetPlainFacts(value, 0, predicted).bits;
    const uint64 extra = facts.bits - bits;
    if (attribute.hasRange && numeric.kind != NumericKind::Float) {
        const auto raw = [](const ConstantValue& bound) noexcept {
            return bound.negative ? 0 - bound.magnitude : bound.magnitude;
        };
        bits = BitsForRange(raw(attribute.maximum) - raw(attribute.minimum));
    } else if (attribute.hasRange &&
               BytecodeNetRangeFits(BoundOf(attribute.minimum), BoundOf(attribute.maximum),
                                    attribute.precision)) {
        // 예측 필드는 범위로 줄인 값과 온전한 실수 가운데 큰 쪽으로 센다(NetSchemaBuilder의
        // BuildReal).
        const uint64 whole = predicted ? bits : 0;
        bits = BitsForRange(BytecodeNetRangeSteps(BoundOf(attribute.minimum),
                                                  BoundOf(attribute.maximum), attribute.precision));
        bits = bits < whole ? whole : bits;
    } else if (attribute.precision != 0.0) {
        bits = StepBits;
    }

    facts.bits = bits + extra;
    return facts;
}

TypeChecker::NetValueFacts TypeChecker::NetStructFacts(uint32 value, uint32 symbol,
                                                       bool predicted) noexcept {
    const Compilation& c = compilation_;
    const usize slot = usize{symbol} * 2 + (predicted ? 1 : 0);
    if (slot >= netStructs_.Size()) {
        if (auto resized = netStructs_.TryResize(c.symbols_.Size() * 2); !resized) {
            binder_.error_ = resized.Error();
            return NetValueFacts{};
        }
    }

    if (netStructs_[slot].state == NetStructState::Known) {
        return netStructs_[slot];
    }

    NetValueFacts facts;
    facts.state = NetStructState::Known;
    if (netStructs_[slot].state == NetStructState::Computing) {
        facts.obstacle = NetObstacle::SelfReference;
        facts.culprit = value;
        return facts;
    }

    netStructs_[slot].state = NetStructState::Computing;
    const uint32 module = c.symbols_[symbol].module;
    const SyntaxTree& tree = c.trees_[module];
    const uint32 members = tree.Child(c.symbols_[symbol].node, 3);
    if (members != NoNode && tree.Node(members).kind == SyntaxKind::List) {
        for (const uint32 member : tree.Children(members)) {
            if (tree.Node(member).kind != SyntaxKind::Field) {
                continue;
            }

            const uint32 field = c.NodeSymbol(module, tree.Child(member, 2));
            if (field == NoSymbol) {
                continue;
            }

            // 멤버의 `@net` 상한을 쓴다(7b-D10).
            const uint32 type = FieldType(field);
            NetFieldAttribute attribute;
            static_cast<void>(NetAttributeOf(module, member, type, attribute));
            const NetValueFacts inner = NetMemberFacts(type, attribute, predicted);
            if (facts.obstacle == NetObstacle::None) {
                facts.obstacle = inner.obstacle;
                facts.culprit = inner.culprit;
            }

            facts.bits = CappedBits(facts.bits + inner.bits);
            facts.largest = inner.largest > facts.largest ? inner.largest : facts.largest;
        }
    }

    netStructs_[slot] = facts;
    return facts;
}

bool TypeChecker::ReportNetObstacle(const CheckContext& context, uint32 at,
                                    const NetValueFacts& facts) noexcept {
    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
    StringView explanation;
    StringView fix;
    switch (facts.obstacle) {
    case NetObstacle::None:
        return false;
    case NetObstacle::OptionalContainer:
        message.Append("The optional container '");
        AppendDisplayType(message, facts.culprit);
        message.Append("' cannot be replicated.");
        explanation = "A container is sent as its elements; an empty one already means no value.";
        fix = "Remove '?', or put the container in a struct.";
        break;
    case NetObstacle::NestedContainer:
        message.Append("A replicated container cannot hold '");
        AppendDisplayType(message, facts.culprit);
        message.Append("' as an element.");
        explanation = "An element is sent as one value, not as another container or an optional "
                      "value.";
        fix = "Put it in a struct, and hold that struct.";
        break;
    case NetObstacle::KeyType:
        message.Append("'");
        AppendDisplayType(message, facts.culprit);
        message.Append("' cannot be a key of a replicated container.");
        explanation = "Keys are 'bool', integers, enums, 'string', 'Soft<T>', 'Class<T>' or "
                      "'InputAction'.";
        fix = "Use one of these types, or replicate an 'Array' of structs.";
        break;
    case NetObstacle::SelfReference:
        message.Append("'");
        AppendDisplayType(message, facts.culprit);
        message.Append("' contains itself, so it cannot be replicated.");
        explanation = "The largest size of a replicated value must be known.";
        fix = "Replicate the items in one 'Array' and refer to them by index.";
        break;
    }

    if (binder_.Succeeded(message)) {
        Report(context, DiagnosticCode::NotReplicable, at, message.View(), explanation, fix);
    }

    return true;
}

void TypeChecker::CheckNetField(const CheckContext& context, uint32 declaration, uint32 at,
                                uint32 type) noexcept {
    // 표준 복제 컨테이너의 `T?`와 다른 컨테이너에 담은 것은 자리의 오류다(S1011).
    if (IsNetCollection(type) ? IsOptional(type)
                              : IsCollection(type) && (IsNetCollection(Argument(type, 0)) ||
                                                       IsNetCollection(Argument(type, 1)))) {
        return;
    }

    NetFieldAttribute attribute;
    const bool readable =
        NetAttributeOf(context.module, declaration, type, attribute) && attribute.readable;
    if (IsNetCollection(type)) {
        CheckNetCollection(context, at, type, attribute, readable);
        return;
    }

    const NetValueFacts facts = NetMemberFacts(type, attribute, attribute.predicted);
    if (ReportNetObstacle(context, at, facts) || !readable || facts.largest <= MaxContainerBits) {
        return;
    }

    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
    const bool direct = IsCollection(type) && facts.largest == facts.bits;
    message.AppendFormat("{} can need {} bits, and a replicated container can use {}.",
                         direct ? "This field" : "A container inside this field", facts.largest,
                         MaxContainerBits);
    if (!binder_.Succeeded(message)) {
        return;
    }

    const bool text =
        direct &&
        (Argument(type, 0) == stringType_ ||
         (CollectionOf(type).kind == CollectionKind::Map && Argument(type, 1) == stringType_));
    Report(context, DiagnosticCode::NetSchemaLimit, at, message.View(),
           "A container is sent whole when one element changes, so its largest size is limited.",
           text     ? "Lower 'MaxCount:' or 'MaxElementBytes:'; without them a container counts 64 "
                      "elements and a string counts 1024 bytes."
           : direct ? "Lower 'MaxCount:' (64 when omitted), or make the element smaller."
                    : "Write '@net(MaxCount: ...)' on that container in the struct.");
}

void TypeChecker::CheckNetCollection(const CheckContext& context, uint32 at, uint32 type,
                                     const NetFieldAttribute& attribute, bool readable) noexcept {
    const uint32 count =
        attribute.maxCount != 0 ? attribute.maxCount : BytecodeNetContainerDefaultCount;
    const uint32 textBytes =
        attribute.maxElementBytes != 0 ? attribute.maxElementBytes : DefaultTextBytes;
    const NetValueFacts element = NetFactsOf(type, count, textBytes, false);
    if (ReportNetObstacle(context, at, element) || !readable) {
        return;
    }

    const uint64 whole = NetFieldBits(element.bits, count);
    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
    StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
    const bool text =
        Argument(type, 0) == stringType_ ||
        (CollectionOf(type).kind == CollectionKind::Map && Argument(type, 1) == stringType_);
    if (element.largest > MaxContainerBits) {
        message.AppendFormat("A container inside this field can need {} bits, and a replicated "
                             "container can use {}.",
                             element.largest, MaxContainerBits);
        fix.Append("Write '@net(MaxCount: ...)' on that container in the struct.");
    } else if (element.bits > MaxNetElementBits) {
        message.AppendFormat("One element can need {} bits, and a replicated element can use {}.",
                             element.bits, MaxNetElementBits);
        fix.Append(text ? StringView("Lower 'MaxElementBytes:' (1024 when omitted).")
                        : StringView("Make the element smaller."));
    } else if (whole > MaxNetFieldBits) {
        // 지금 원소로 담을 수 있는 가장 큰 수다. 기록이 상한 안이므로 1 이상이다.
        uint32 fitting = count;
        const uint64 most = MaxNetFieldBits / element.bits;
        fitting = most < fitting ? static_cast<uint32>(most) : fitting;
        while (fitting > 1 && NetFieldBits(element.bits, fitting) > MaxNetFieldBits) {
            --fitting;
        }

        message.AppendFormat("This field can need {} bits, and a replicated field can use {}.",
                             whole, MaxNetFieldBits);
        fix.AppendFormat("Write 'MaxCount: {}' or less (1024 when omitted), or make the element "
                         "smaller{}.",
                         fitting, text ? " with 'MaxElementBytes:'" : "");
    } else {
        return;
    }

    if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
        Report(context, DiagnosticCode::NetSchemaLimit, at, message.View(),
               "The largest size of every element and of the whole field is limited.", fix.View());
    }
}

void TypeChecker::CheckRpcArgumentSize(const CheckContext& context, uint32 at,
                                       uint32 type) noexcept {
    const NetValueFacts facts = NetFactsOf(type, DefaultCount, DefaultTextBytes, false);
    if (ReportNetObstacle(context, at, facts) || facts.largest <= MaxArgumentContainerBits) {
        return;
    }

    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
    const bool direct = IsCollection(type) && facts.largest == facts.bits;
    message.AppendFormat("{} can need {} bits, and a container in an RPC argument can use {}.",
                         direct ? "This argument" : "A container inside this argument",
                         facts.largest, MaxArgumentContainerBits);
    if (binder_.Succeeded(message)) {
        Report(context, DiagnosticCode::NetSchemaLimit, at, message.View(),
               "Without '@net' limits a container counts 64 elements and a string counts 1024 "
               "bytes.",
               direct ? StringView("Put the container in a struct and write '@net(MaxCount: ...)' "
                                   "or '@net(MaxElementBytes: ...)' on it there.")
                      : StringView("Write '@net(MaxCount: ...)' or '@net(MaxElementBytes: ...)' on "
                                   "that container in the struct."));
    }
}

void TypeChecker::CheckNetClassLimits(const CheckContext& context, uint32 symbol) noexcept {
    const Compilation& c = compilation_;
    Array<uint32> chain(allocator_);
    for (uint32 at = symbol; at != NoSymbol && c.symbols_[at].kind == SymbolKind::Class &&
                             chain.Size() < c.symbols_.Size();
         at = c.symbols_[at].base) {
        if (auto pushed = chain.TryPushBack(at); !pushed) {
            binder_.error_ = pushed.Error();
            return;
        }
    }

    StringView groups[MaxGroups];
    usize groupCount = 0;
    usize fieldCount = 0;
    usize rpcCount = 0;
    bool rpcsReported = false;
    bool fieldsReported = false;
    bool groupsReported = false;
    for (usize step = chain.Size(); step > 0; --step) {
        const Symbol& entry = c.symbols_[chain[step - 1]];
        const bool own = step == 1;
        const SyntaxTree& tree = c.trees_[entry.module];
        const uint32 members = tree.Child(entry.node, 4);
        if (members == NoNode || tree.Node(members).kind != SyntaxKind::List) {
            continue;
        }

        for (const uint32 member : tree.Children(members)) {
            if (tree.Node(member).kind == SyntaxKind::Function) {
                // 재정의는 기반의 RPC다(번호가 늘지 않는다).
                const uint32 function = c.NodeSymbol(entry.module, tree.Child(member, 2));
                if (function == NoSymbol ||
                    (c.symbols_[function].flags & SymbolFlags::Override) != 0 ||
                    !HasAttribute(entry.module, member, "rpc")) {
                    continue;
                }

                ++rpcCount;
                if (rpcCount > MaxRpcs && !rpcsReported) {
                    rpcsReported = true;
                    if (own) {
                        Report(context, DiagnosticCode::NetSchemaLimit, tree.Child(member, 2),
                               "A class can have 256 '@rpc' functions, counting its base classes.",
                               "Every RPC has a number that is sent with it.",
                               "Send several messages through one RPC that takes an enum or a "
                               "struct.");
                    }
                }

                continue;
            }

            if (tree.Node(member).kind != SyntaxKind::Field ||
                !HasAttribute(entry.module, member, "net")) {
                continue;
            }

            // 기반에서 이미 넘었으면 그 클래스가 알린다.
            ++fieldCount;
            if (fieldCount > MaxFields && !fieldsReported) {
                fieldsReported = true;
                if (own) {
                    Report(context, DiagnosticCode::NetSchemaLimit, tree.Child(member, 2),
                           "A class can have 256 '@net' fields, counting its base classes.",
                           "Every replicated field has a number that is sent with it.",
                           "Put related fields in a struct.");
                }
            }

            NetFieldAttribute attribute;
            const uint32 field = c.NodeSymbol(entry.module, tree.Child(member, 2));
            if (!NetAttributeOf(entry.module, member, field == NoSymbol ? NoType : FieldType(field),
                                attribute) ||
                attribute.group.IsEmpty()) {
                continue;
            }

            bool known = false;
            for (usize index = 0; index < groupCount; ++index) {
                known = known || SameLiteral(groups[index], attribute.group);
            }

            if (known) {
                continue;
            }

            if (groupCount < MaxGroups) {
                groups[groupCount++] = attribute.group;
            } else if (!groupsReported) {
                groupsReported = true;
                if (own) {
                    Report(context, DiagnosticCode::NetSchemaLimit, tree.Child(member, 2),
                           "A class can use 8 different '@net' groups, counting its base classes.",
                           "Every group is checked for every connection.",
                           "Use a group that the class already has.");
                }
            }
        }
    }
}

} // namespace rocks::sparks::detail
