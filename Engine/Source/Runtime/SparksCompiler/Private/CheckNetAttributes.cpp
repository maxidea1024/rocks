#include <Core/Math/MathUtility.h>
#include <SparksCompiler/LanguageCatalog.h>

#include "AttributeValues.h"
#include "CompilationChecker.h"
#include "TypeChecker.h"

// `@net`·`@rpc` 인자 검사다(Docs/Design/SparksLanguage 3.13절·14.2절·14.4절 — S0623). 인자의 순서는
// 자리 이름(짧은 이름) 먼저, 이름 지정 인자 나중이다. attribute 하나에 진단은 하나이고 틀린 그
// 인자를 가리킨다. 언어 서버가 쓰는 인자 목록(LanguageAttributeArguments)도 여기 둔다.

namespace rocks::sparks::detail {

namespace {

// 순서가 BytecodeNetCondition의 None 다음과 같다.
constexpr StringView NetConditions[] = {"OwnerOnly", "SkipOwner", "InitialOnly"};
constexpr usize NetConditionCount = sizeof(NetConditions) / sizeof(NetConditions[0]);
constexpr StringView NetPredicted = "Predicted";
constexpr StringView NetPredictedCondition = "OwnerOnly"; // `Predicted`와 함께 쓰는 유일한 조건

// `@net`의 이름 지정 인자다(비트 순서).
enum NetArgument : uint32 {
    NetGroup = 0,
    NetMin,
    NetMax,
    NetPrecision,
    NetMaxCount,
    NetMaxElementBytes,
    NetArgumentCount
};

constexpr StringView NetArgumentNames[NetArgumentCount] = {
    "Group", "Min", "Max", "Precision", "MaxCount", "MaxElementBytes"};

// 순서가 BytecodeRpcTarget과 같다.
constexpr StringView RpcTargets[] = {"Server", "AllClients", "OwnerClient"};
constexpr StringView RpcReliable = "Reliable"; // 쓰지 않으면 `Unreliable`이다
constexpr StringView RpcReliability[] = {RpcReliable, "Unreliable"};
constexpr StringView RpcSkipOwner = "SkipOwner";
constexpr StringView RpcSkipOwnerTarget = "AllClients";
constexpr StringView RpcServerTarget = "Server";

// `@rpc`의 이름 지정 인자다(비트 순서).
enum RpcArgument : uint32 {
    RpcRateLimit = 0,
    RpcBurst,
    RpcValidate,
    RpcArgumentCount
};

constexpr StringView RpcArgumentNames[RpcArgumentCount] = {"RateLimit", "Burst", "Validate"};

// names에서 name의 번호다(없으면 names.Size()).
usize NetWordIndex(Span<const StringView> names, StringView name) noexcept {
    usize index = 0;
    while (index < names.Size() && names[index] != name) {
        ++index;
    }

    return index;
}

bool IsNetWord(Span<const StringView> names, StringView name) noexcept {
    return !name.IsEmpty() && NetWordIndex(names, name) < names.Size();
}

// 0보다 큰 유한한 숫자인지다(`Precision:`·`RateLimit:`).
bool IsPositiveNumber(const ConstantValue& value) noexcept {
    if (value.kind == ConstantValue::Kind::None) {
        return false;
    }

    const double number = BoundOf(value);
    return math::IsFinite(number) && number > 0.0;
}

// 1 이상 int32 범위의 정수인지다(`Burst:`).
bool IsPositiveCount(const ConstantValue& value) noexcept {
    return FitsInt32(value) && !value.negative && value.magnitude >= 1;
}

// `@net`의 상한(원소 수, 문자열 byte)이 될 수 있는 값인지다.
bool IsNetLimit(const ConstantValue& value) noexcept {
    return IsPositiveCount(value) && value.magnitude <= BytecodeNetMaxCount;
}

} // namespace

StringView TypeChecker::ArgumentKey(uint32 module, uint32 argument) const noexcept {
    const uint32 nameNode = compilation_.trees_[module].Child(argument, 0);
    return nameNode == NoNode ? StringView() : TokenText(module, nameNode);
}

StringView TypeChecker::ArgumentWord(uint32 module, uint32 argument) const noexcept {
    const SyntaxTree& tree = compilation_.trees_[module];
    const uint32 value = tree.Child(argument, 1);
    return tree.Child(argument, 0) == NoNode && value != NoNode &&
                   tree.Node(value).kind == SyntaxKind::Identifier
               ? TokenText(module, value)
               : StringView();
}

void TypeChecker::ReportAttributeArgument(const CheckContext& context, uint32 at,
                                          StringView message, StringView fix) noexcept {
    Report(context, DiagnosticCode::AttributeArgument, at, message,
           "Attributes take only the arguments listed for them.", fix);
}

bool TypeChecker::CheckRangeBound(const CheckContext& context, uint32 argument, uint32 type,
                                  ConstantValue& bound) noexcept {
    // 범위 규칙(SL 3.13, ScriptRuntime 35장 32.107절 f3b-D2): 숫자 필드만, 정수 필드는 정수, 부호
    // 없는 필드는 음수 아님, 필드 타입에 들어감.
    const NumericInfo numeric = type == NoType ? NumericInfo{} : Numeric(type);
    const bool integer =
        numeric.kind == NumericKind::Signed || numeric.kind == NumericKind::Unsigned;
    if (type != NoType && numeric.kind == NumericKind::None) {
        ReportAttributeArgument(context, argument, "'Min' and 'Max' are only for number fields.",
                                "Remove the range.");
        return false;
    }

    const uint32 value = compilation_.trees_[context.module].Child(argument, 1);
    bound = AttributeNumber(context.module, value, integer, false);
    if (bound.kind == ConstantValue::Kind::None) {
        ReportAttributeArgument(
            context, value == NoNode ? argument : value,
            integer ? StringView("A range bound of an integer field is an integer or an integer "
                                 "constant.")
                    : StringView("A range bound is a number or a number constant."),
            "Write a number, as in 'Min: 0'.");
        return false;
    }

    if (numeric.kind == NumericKind::Unsigned && bound.negative) {
        ReportAttributeArgument(context, value,
                                "A range bound of an unsigned field is not negative.",
                                "Write 0 or a positive bound.");
        return false;
    }

    if (numeric.kind != NumericKind::None && !EditRangeFits(bound, numeric)) {
        StringBuilder<CompilationMessageInlineBytes> message(allocator_);
        message.AppendFormat("The range bound does not fit the field type '{}'.",
                             EditRangeTypeName(numeric));
        if (binder_.Succeeded(message)) {
            ReportAttributeArgument(context, value, message.View(),
                                    "Write a bound inside the type's range.");
        }

        return false;
    }

    return true;
}

bool TypeChecker::CheckRangeOrder(const CheckContext& context, uint32 last, uint32 type,
                                  const ConstantValue& minimum,
                                  const ConstantValue& maximum) noexcept {
    const NumericInfo numeric = type == NoType ? NumericInfo{} : Numeric(type);
    if (numeric.kind == NumericKind::None ||
        !(numeric.kind == NumericKind::Float ? BoundOf(minimum) > BoundOf(maximum)
                                             : EditRangeIntegerGreater(minimum, maximum))) {
        return true;
    }

    ReportAttributeArgument(context, last, "'Min' is greater than 'Max'.", "Swap the bounds.");
    return false;
}

void TypeChecker::CheckNetArguments(const CheckContext& context, uint32 declaration,
                                    uint32 attribute, Span<const uint32> arguments) noexcept {
    const Compilation& c = compilation_;
    const SyntaxTree& tree = c.trees_[context.module];
    const uint32 field = c.NodeSymbol(context.module, tree.Child(declaration, 2));
    const uint32 written = field == NoSymbol ? NoType : FieldType(field);
    // `T?` 필드는 값이 있을 때의 타입으로 본다(없음은 따로 한 bit를 보낸다).
    const uint32 type = written == NoType ? NoType : NonOptional(written);
    // struct 멤버는 값을 줄이는 인자만 받는다(ScriptRuntime 56장 7b-D10).
    const uint32 owner = field == NoSymbol ? NoSymbol : c.symbols_[field].owner;
    if (owner != NoSymbol && c.symbols_[owner].kind == SymbolKind::Struct) {
        uint32 wrong = arguments.IsEmpty() ? attribute : NoNode;
        for (const uint32 argument : arguments) {
            const StringView key = ArgumentKey(context.module, argument);
            if (wrong == NoNode && (key.IsEmpty() || key == NetArgumentNames[NetGroup])) {
                wrong = argument;
            }
        }

        if (wrong != NoNode) {
            ReportAttributeArgument(context, wrong,
                                    "On a struct field '@net' takes 'Min:', 'Max:', 'Precision:', "
                                    "'MaxCount:' and 'MaxElementBytes:', at least one of them.",
                                    "Write '@net(MaxCount: 32)', and choose who receives the value "
                                    "on the class field that holds the struct.");
            return;
        }
    }

    StringView condition;
    bool predicted = false;
    uint32 seen[NetArgumentCount] = {NoNode, NoNode, NoNode, NoNode, NoNode, NoNode};
    ConstantValue minimum;
    ConstantValue maximum;
    ConstantValue precision;
    bool named = false;
    for (const uint32 argument : arguments) {
        const StringView key = ArgumentKey(context.module, argument);
        const uint32 value = tree.Child(argument, 1);
        const uint32 at = value == NoNode ? argument : value;
        if (key.IsEmpty()) {
            const StringView word = ArgumentWord(context.module, argument);
            if (!named && !predicted && condition.IsEmpty() && IsNetWord(NetConditions, word)) {
                condition = word;
                continue;
            }

            if (!named && !predicted && word == NetPredicted) {
                if (!condition.IsEmpty() && condition != NetPredictedCondition) {
                    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
                    message.AppendFormat("'Predicted' cannot be combined with '{}'.", condition);
                    if (binder_.Succeeded(message)) {
                        ReportAttributeArgument(
                            context, argument, message.View(),
                            "Write '@net(Predicted)' or '@net(OwnerOnly, Predicted)'.");
                    }

                    return;
                }

                if (IsNetCollection(type)) {
                    ReportAttributeArgument(context, argument,
                                            "'Predicted' cannot be used on 'NetArray', 'NetList', "
                                            "'NetMap' and 'NetSet' fields.",
                                            "Remove 'Predicted'.");
                    return;
                }

                predicted = true;
                continue;
            }

            ReportAttributeArgument(
                context, argument,
                "'@net' takes one of 'OwnerOnly', 'SkipOwner' and 'InitialOnly', then "
                "'Predicted', then named arguments.",
                "Write '@net(OwnerOnly)'.");
            return;
        }

        named = true;
        const usize slot = NetWordIndex(NetArgumentNames, key);
        if (slot == NetArgumentCount || seen[slot] != NoNode) {
            ReportAttributeArgument(context, argument,
                                    "'@net' takes 'Group:', 'Min:', 'Max:', 'Precision:', "
                                    "'MaxCount:' and 'MaxElementBytes:' once each.",
                                    "Write '@net(Min: 0, Max: 100)'.");
            return;
        }

        seen[slot] = argument;
        switch (static_cast<NetArgument>(slot)) {
        case NetGroup:
            if (predicted) {
                ReportAttributeArgument(context, argument,
                                        "'Group' cannot be combined with 'Predicted'.",
                                        "Remove one of them.");
                return;
            }

            if (!PlainString(tree, value) ||
                !IdentifierLiteral(NodeSource(context.module, value))) {
                ReportAttributeArgument(
                    context, at,
                    "'Group' is a string of ASCII letters, digits and '_' that does not start "
                    "with a digit.",
                    "Write '@net(Group: \"Team\")'.");
                return;
            }

            break;
        case NetMin:
        case NetMax:
            if (!CheckRangeBound(context, argument, type, slot == NetMin ? minimum : maximum)) {
                return;
            }

            break;
        case NetPrecision:
            if (type != NoType && Numeric(type).kind != NumericKind::Float &&
                !IsLanguage(type, "vec3")) {
                ReportAttributeArgument(context, argument,
                                        "'Precision' is only for float and 'vec3' fields.",
                                        "Remove 'Precision:'.");
                return;
            }

            precision = AttributeNumber(context.module, value, false, true);
            if (!IsPositiveNumber(precision)) {
                ReportAttributeArgument(context, at,
                                        "'Precision' is a number or a number constant greater "
                                        "than 0.",
                                        "Write '@net(Precision: 0.1)'.");
                return;
            }

            break;
        case NetMaxCount: {
            if (type != NoType && type != stringType_ && !IsCollection(type)) {
                ReportAttributeArgument(context, argument,
                                        "'MaxCount' is only for 'string' and container fields.",
                                        "Remove 'MaxCount:'.");
                return;
            }

            if (!IsNetLimit(AttributeNumber(context.module, value, true, true))) {
                ReportAttributeArgument(context, at, "'MaxCount' is an integer from 1 to 65535.",
                                        "Write '@net(MaxCount: 64)'.");
                return;
            }

            break;
        }
        case NetMaxElementBytes: {
            const bool map = CollectionOf(type).kind == CollectionKind::Map;
            const bool holdsText =
                type == NoType ||
                (IsCollection(type) &&
                 (Argument(type, 0) == stringType_ || (map && Argument(type, 1) == stringType_)));
            if (!holdsText) {
                ReportAttributeArgument(context, argument,
                                        "'MaxElementBytes' is only for containers of 'string'.",
                                        "Remove 'MaxElementBytes:'.");
                return;
            }

            if (!IsNetLimit(AttributeNumber(context.module, value, true, true))) {
                ReportAttributeArgument(context, at,
                                        "'MaxElementBytes' is an integer from 1 to 65535.",
                                        "Write '@net(MaxCount: 16, MaxElementBytes: 32)'.");
                return;
            }

            break;
        }
        case NetArgumentCount:
            break;
        }
    }

    if ((seen[NetMin] == NoNode) != (seen[NetMax] == NoNode)) {
        ReportAttributeArgument(context, seen[NetMin] == NoNode ? seen[NetMax] : seen[NetMin],
                                "'@net' takes 'Min:' and 'Max:' together.",
                                "Write both, as in '@net(Min: 0, Max: 100)'.");
        return;
    }

    if (seen[NetMin] != NoNode) {
        // 원문에서 뒤에 쓴 쪽을 가리킨다(`@edit`과 같다).
        const bool minimumLast =
            tree.Node(seen[NetMin]).span.begin > tree.Node(seen[NetMax]).span.begin;
        const uint32 last = seen[minimumLast ? NetMin : NetMax];
        static_cast<void>(CheckRangeOrder(context, last, type, minimum, maximum) &&
                          CheckNetRange(context, last, type, minimum, maximum, precision));
    }
}

bool TypeChecker::CheckNetRange(const CheckContext& context, uint32 last, uint32 type,
                                const ConstantValue& minimum, const ConstantValue& maximum,
                                const ConstantValue& precision) noexcept {
    const NumericKind kind = type == NoType ? NumericKind::None : Numeric(type).kind;
    if (kind == NumericKind::None) {
        return true;
    }

    const bool wider = kind == NumericKind::Float ? BoundOf(maximum) > BoundOf(minimum)
                                                  : EditRangeIntegerGreater(maximum, minimum);
    if (!wider) {
        ReportAttributeArgument(context, last, "'Min' and 'Max' of '@net' must differ.",
                                "Write a range that holds every value the field can have.");
        return false;
    }

    if (kind != NumericKind::Float) {
        return true;
    }

    if (precision.kind == ConstantValue::Kind::None) {
        ReportAttributeArgument(context, last, "A range of a float field needs 'Precision:'.",
                                "Write '@net(Min: 0, Max: 1, Precision: 0.01)'.");
        return false;
    }

    if (!BytecodeNetRangeFits(BoundOf(minimum), BoundOf(maximum), BoundOf(precision))) {
        ReportAttributeArgument(context, last,
                                "The range has more than 4294967295 steps of 'Precision'.",
                                "Write a larger 'Precision:' or a smaller range.");
        return false;
    }

    return true;
}

bool TypeChecker::NetAttributeOf(uint32 module, uint32 declaration, uint32 type,
                                 NetFieldAttribute& out) noexcept {
    const SyntaxTree& tree = compilation_.trees_[module];
    const uint32 attributes = tree.Child(declaration, 1);
    if (attributes == NoNode || tree.Node(attributes).kind != SyntaxKind::List) {
        return false;
    }

    out = NetFieldAttribute{};
    for (const uint32 attribute : tree.Children(attributes)) {
        if (tree.Node(attribute).kind != SyntaxKind::Attribute ||
            TokenText(module, attribute) != "net") {
            continue;
        }

        const uint32 list = tree.Child(attribute, 0);
        if (list == NoNode || tree.Node(list).kind != SyntaxKind::List) {
            return true;
        }

        const NumericKind kind =
            type == NoType ? NumericKind::None : Numeric(NonOptional(type)).kind;
        const bool integer = kind == NumericKind::Signed || kind == NumericKind::Unsigned;
        bool hasMinimum = false;
        bool hasMaximum = false;
        for (const uint32 argument : tree.Children(list)) {
            const StringView key = ArgumentKey(module, argument);
            const uint32 value = tree.Child(argument, 1);
            if (key.IsEmpty()) {
                const StringView word = ArgumentWord(module, argument);
                const usize condition = NetWordIndex(NetConditions, word);
                if (word == NetPredicted) {
                    out.predicted = true;
                } else if (!word.IsEmpty() && condition < NetConditionCount) {
                    out.condition = static_cast<BytecodeNetCondition>(condition + 1);
                } else {
                    out.readable = false;
                }

                continue;
            }

            // 상한 인자다. 규칙에 맞지 않으면 읽지 못한 것이다.
            auto limit = [&](uint32& into) noexcept {
                const ConstantValue number = AttributeNumber(module, value, true, true);
                out.readable = out.readable && IsNetLimit(number);
                into = IsNetLimit(number) ? static_cast<uint32>(number.magnitude) : 0;
            };
            switch (NetWordIndex(NetArgumentNames, key)) {
            case NetGroup:
                out.readable = out.readable && PlainString(tree, value) &&
                               IdentifierLiteral(NodeSource(module, value));
                out.group = out.readable ? NodeSource(module, value) : StringView();
                break;
            case NetMin:
                out.minimum = AttributeNumber(module, value, integer, false);
                hasMinimum = out.minimum.kind != ConstantValue::Kind::None;
                break;
            case NetMax:
                out.maximum = AttributeNumber(module, value, integer, false);
                hasMaximum = out.maximum.kind != ConstantValue::Kind::None;
                break;
            case NetPrecision: {
                const ConstantValue number = AttributeNumber(module, value, false, true);
                out.readable = out.readable && IsPositiveNumber(number);
                out.precision = IsPositiveNumber(number) ? BoundOf(number) : 0.0;
                break;
            }
            case NetMaxCount:
                limit(out.maxCount);
                break;
            case NetMaxElementBytes:
                limit(out.maxElementBytes);
                break;
            default:
                out.readable = false;
                break;
            }
        }

        out.hasRange = hasMinimum && hasMaximum;
        out.readable = out.readable && hasMinimum == hasMaximum;
        return true;
    }

    return false;
}

void TypeChecker::CheckRpcArguments(const CheckContext& context, uint32 attribute,
                                    Span<const uint32> arguments) noexcept {
    const SyntaxTree& tree = compilation_.trees_[context.module];
    auto misuse = [&](uint32 at) noexcept {
        ReportAttributeArgument(context, at,
                                "'@rpc' takes 'Server', 'AllClients' or 'OwnerClient', then "
                                "optionally 'Reliable' or 'Unreliable', then 'SkipOwner' or "
                                "named arguments.",
                                "Write '@rpc(Server, Reliable)'.");
    };
    if (arguments.IsEmpty()) {
        misuse(attribute);
        return;
    }

    const StringView target = ArgumentWord(context.module, arguments[0]);
    if (!IsNetWord(RpcTargets, target)) {
        misuse(arguments[0]);
        return;
    }

    usize index = 1;
    if (index < arguments.Size() &&
        IsNetWord(RpcReliability, ArgumentWord(context.module, arguments[index]))) {
        ++index;
    }

    if (index < arguments.Size() &&
        ArgumentWord(context.module, arguments[index]) == RpcSkipOwner) {
        if (target != RpcSkipOwnerTarget) {
            ReportAttributeArgument(context, arguments[index],
                                    "'SkipOwner' is only for '@rpc(AllClients)'.",
                                    "Remove 'SkipOwner'.");
            return;
        }

        ++index;
    }

    uint32 seen[RpcArgumentCount] = {NoNode, NoNode, NoNode};
    for (; index < arguments.Size(); ++index) {
        const uint32 argument = arguments[index];
        const StringView key = ArgumentKey(context.module, argument);
        const uint32 value = tree.Child(argument, 1);
        const uint32 at = value == NoNode ? argument : value;
        if (key.IsEmpty()) {
            misuse(argument);
            return;
        }

        const usize slot = NetWordIndex(RpcArgumentNames, key);
        if (slot == RpcArgumentCount || seen[slot] != NoNode) {
            ReportAttributeArgument(
                context, argument, "'@rpc' takes 'RateLimit:', 'Burst:' and 'Validate:' once each.",
                "Write '@rpc(Server, RateLimit: 5, Validate: CanUse)'.");
            return;
        }

        seen[slot] = argument;
        if (target != RpcServerTarget) {
            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("'{}' is only for '@rpc(Server)'.", key);
            if (binder_.Succeeded(message)) {
                ReportAttributeArgument(context, argument, message.View(), "Remove the argument.");
            }

            return;
        }

        switch (static_cast<RpcArgument>(slot)) {
        case RpcRateLimit:
            if (!IsPositiveNumber(AttributeNumber(context.module, value, false, true))) {
                ReportAttributeArgument(context, at,
                                        "'RateLimit' is the number of calls allowed per second, "
                                        "greater than 0.",
                                        "Write '@rpc(Server, RateLimit: 5)'.");
                return;
            }

            break;
        case RpcBurst:
            if (!IsPositiveCount(AttributeNumber(context.module, value, true, true))) {
                ReportAttributeArgument(context, at,
                                        "'Burst' is an integer of 1 or more in the int32 range.",
                                        "Write '@rpc(Server, RateLimit: 5, Burst: 10)'.");
                return;
            }

            break;
        case RpcValidate:
            if (value == NoNode || tree.Node(value).kind != SyntaxKind::Identifier) {
                ReportAttributeArgument(context, at,
                                        "'Validate' is the name of a function of this class.",
                                        "Write '@rpc(Server, Validate: CanUse)'.");
                return;
            }

            break;
        case RpcArgumentCount:
            break;
        }
    }

    if (seen[RpcBurst] != NoNode && seen[RpcRateLimit] == NoNode) {
        ReportAttributeArgument(context, seen[RpcBurst], "'Burst' needs 'RateLimit:'.",
                                "Write '@rpc(Server, RateLimit: 5, Burst: 10)'.");
    }
}

bool TypeChecker::RpcAttributeOf(uint32 function, RpcFunctionAttribute& out) noexcept {
    uint32 module = 0;
    const uint32 attribute = RpcAttribute(function, module);
    if (attribute == NoNode) {
        return false;
    }

    out = RpcFunctionAttribute{};
    const SyntaxTree& tree = compilation_.trees_[module];
    const uint32 list = tree.Child(attribute, 0);
    const Span<const uint32> arguments = list == NoNode || tree.Node(list).kind != SyntaxKind::List
                                             ? Span<const uint32>()
                                             : tree.Children(list);
    const usize target = arguments.IsEmpty()
                             ? sizeof(RpcTargets) / sizeof(RpcTargets[0])
                             : NetWordIndex(RpcTargets, ArgumentWord(module, arguments[0]));
    if (target >= sizeof(RpcTargets) / sizeof(RpcTargets[0])) {
        out.readable = false;
        return true;
    }

    out.target = static_cast<BytecodeRpcTarget>(target);
    for (usize index = 1; index < arguments.Size(); ++index) {
        const uint32 argument = arguments[index];
        const StringView key = ArgumentKey(module, argument);
        const uint32 value = tree.Child(argument, 1);
        if (key.IsEmpty()) {
            const StringView word = ArgumentWord(module, argument);
            out.reliable = out.reliable || word == RpcReliable;
            out.skipOwner = out.skipOwner || word == RpcSkipOwner;
            out.readable =
                out.readable && (IsNetWord(RpcReliability, word) || word == RpcSkipOwner);
            continue;
        }

        switch (NetWordIndex(RpcArgumentNames, key)) {
        case RpcRateLimit: {
            const ConstantValue number = AttributeNumber(module, value, false, true);
            out.readable = out.readable && IsPositiveNumber(number);
            out.rateLimit = IsPositiveNumber(number) ? BoundOf(number) : 0.0;
            break;
        }
        case RpcBurst: {
            const ConstantValue number = AttributeNumber(module, value, true, true);
            out.readable = out.readable && IsPositiveCount(number);
            out.burst = IsPositiveCount(number) ? static_cast<uint32>(number.magnitude) : 0;
            break;
        }
        case RpcValidate:
            out.readable =
                out.readable && value != NoNode && tree.Node(value).kind == SyntaxKind::Identifier;
            out.validator = out.readable ? TokenText(module, value) : StringView();
            break;
        default:
            out.readable = false;
            break;
        }
    }

    return true;
}

uint32 TypeChecker::RpcValidateArgument(uint32 module, uint32 function) const noexcept {
    const SyntaxTree& tree = compilation_.trees_[module];
    const uint32 attributes = tree.Child(function, 1);
    if (attributes == NoNode || tree.Node(attributes).kind != SyntaxKind::List) {
        return NoNode;
    }

    for (const uint32 attribute : tree.Children(attributes)) {
        if (tree.Node(attribute).kind != SyntaxKind::Attribute ||
            TokenText(module, attribute) != "rpc") {
            continue;
        }

        const uint32 list = tree.Child(attribute, 0);
        if (list == NoNode || tree.Node(list).childCount == 0 ||
            ArgumentWord(module, tree.Child(list, 0)) != RpcServerTarget) {
            return NoNode;
        }

        for (const uint32 argument : tree.Children(list)) {
            const uint32 value = tree.Child(argument, 1);
            if (ArgumentKey(module, argument) == RpcArgumentNames[RpcValidate]) {
                return value != NoNode && tree.Node(value).kind == SyntaxKind::Identifier ? value
                                                                                          : NoNode;
            }
        }

        return NoNode;
    }

    return NoNode;
}

} // namespace rocks::sparks::detail

namespace rocks::sparks {

namespace {

// 자리 순서(stage)다: 뒤 자리의 인자를 쓴 다음에는 앞 자리를 쓸 수 없다.
constexpr uint8 StageFirst = 0;
constexpr uint8 StageSecond = 1;
constexpr uint8 StageThird = 2;
constexpr uint8 StageNamed = 3;

constexpr LanguageAttributeArgument AttributeArgumentTable[] = {
    {"edit", "Min:", StageNamed, false, "", false, "The smallest value the editor accepts.", ""},
    {"edit", "Max:", StageNamed, false, "", false, "The largest value the editor accepts.", ""},
    {"net", "OwnerOnly", StageFirst, false, "", false,
     "Replicates only to the connection that owns the object.", "", true},
    {"net", "SkipOwner", StageFirst, false, "", false,
     "Replicates to every connection except the owner.", "", true},
    {"net", "InitialOnly", StageFirst, false, "", false,
     "Sent once when the object is created; later changes are not sent.", "", true},
    {"net", "Predicted", StageSecond, false, "OwnerOnly", true,
     "The controlling client writes it ahead of the server in 'NetStep' and is corrected later.",
     "", true},
    {"net", "Group:", StageNamed, false, "", false,
     "Replicates only to connections that are in this group of the object.", "Predicted", true},
    {"net", "Min:", StageNamed, false, "", false,
     "The smallest value sent. Written together with 'Max:'.", ""},
    {"net", "Max:", StageNamed, false, "", false,
     "The largest value sent. Written together with 'Min:'.", ""},
    {"net", "Precision:", StageNamed, false, "", false,
     "The step to which float and 'vec3' values are rounded when sent.", ""},
    {"net", "MaxCount:", StageNamed, false, "", false,
     "The most string bytes or container elements sent. A longer value is not sent.", ""},
    {"net", "MaxElementBytes:", StageNamed, false, "", false,
     "The most bytes of each string in the container. 1024 when omitted.", ""},
    {"rpc", "Server", StageFirst, false, "", false,
     "The owning client calls it and the server runs it.", ""},
    {"rpc", "AllClients", StageFirst, false, "", false,
     "The server calls it and every client that has the object runs it.", ""},
    {"rpc", "OwnerClient", StageFirst, false, "", false,
     "The server calls it and the owning client runs it.", ""},
    {"rpc", "Reliable", StageSecond, true, "", false,
     "Always arrives, in the order of the calls on the same actor.", ""},
    {"rpc", "Unreliable", StageSecond, true, "", false,
     "May be lost or arrive out of order. This is the default.", ""},
    {"rpc", "SkipOwner", StageThird, true, "AllClients", false,
     "Not sent to the connection that owns the object.", ""},
    {"rpc", "RateLimit:", StageNamed, true, "Server", false,
     "Calls allowed per second for each connection. Extra calls are dropped.", ""},
    {"rpc", "Burst:", StageNamed, true, "Server", false,
     "Calls allowed at once. When omitted it is twice 'RateLimit:', rounded up.", ""},
    {"rpc", "Validate:", StageNamed, true, "Server", false,
     "The server runs this check before the body. 'false' means a normal client could never send "
     "these arguments, and the caller is disconnected. To refuse a request by a game rule, "
     "'return' from the RPC body instead.",
     ""},
    {"tick", "Phase:", StageNamed, false, "", false,
     "When in the frame it runs: 'PrePhysics', 'PostPhysics' or 'PreRender'.", ""},
    {"tick", "Interval:", StageNamed, false, "", false, "Seconds between runs.", ""},
    {"tick", "Priority:", StageNamed, false, "", false,
     "A smaller number runs earlier in the same phase.", ""},
    {"cvar", "Help:", StageNamed, true, "", false, "The description of the CVar.", ""},
    {"cvar", "Min:", StageNamed, true, "", false, "The smallest value of the CVar.", ""},
    {"cvar", "Max:", StageNamed, true, "", false, "The largest value of the CVar.", ""},
};

} // namespace

Span<const LanguageAttributeArgument> LanguageAttributeArguments() noexcept {
    return Span<const LanguageAttributeArgument>(
        AttributeArgumentTable, sizeof(AttributeArgumentTable) / sizeof(AttributeArgumentTable[0]));
}

} // namespace rocks::sparks
