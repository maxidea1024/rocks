#include "ExchangeRigConnectors.h"

#include "ExchangeRigValue.h"

#include <Base/Compiler.h>
#include <Core/Move.h>

namespace rocks::exchange_detail {

namespace exchange_rig_connectors {

using Field = ExchangeField;
constexpr ExchangeControlRigRow Row = ExchangeControlRigRow::Connectors;

// UE EConnectorType이다.
enum class ConnectorType : uint8 {
    Primary,
    Secondary
};
constexpr StringView ConnectorTypeNames[] = {"Primary", "Secondary"};

constexpr StringView AllRule = "/Script/ControlRig.RigAndConnectionRule";
constexpr StringView AnyRule = "/Script/ControlRig.RigOrConnectionRule";
constexpr StringView KindRule = "/Script/ControlRig.RigTypeConnectionRule";
constexpr StringView TagRule = "/Script/ControlRig.RigTagConnectionRule";
constexpr StringView ChildRule = "/Script/ControlRig.RigChildOfPrimaryConnectionRule";
constexpr StringView CountRule = "/Script/ControlRig.RigArraySizeConnectionRule";

constexpr uint32 MaxDepth = 16;
constexpr usize MaxRules = 256;

} // namespace exchange_rig_connectors

Result<void> ExchangeRigConnectors::Read(JsonValue element, StringView text, Name name) noexcept {
    using namespace exchange_rig_connectors;
    const JsonValue settings = Member(element, "settings");
    ControlRigConnector connector(context_.allocator);
    connector.name = name;
    ConnectorType type = ConnectorType::Primary;
    const Field fields[] = {
        {"Type", type, ConnectorTypeNames}, {"bOptional", connector.isOptional},
        {"bIsArray", connector.isArray},    {"bPostConstruction", connector.isAfterConstruction},
        Field::Ignored("Description"),
    };
    ExchangeFieldReader reader = context_.MakeReader(Row, text);
    if (auto read = reader.Read(settings, fields); !read) {
        return read;
    }

    connector.isPrimary = type == ConnectorType::Primary && !hasPrimary_;
    if (type == ConnectorType::Primary && hasPrimary_) {
        if (auto warned = context_.WarnItem(
                Row, text, "the rig already has a primary connector; this one is secondary");
            !warned) {
            return warned;
        }
    }

    if (connector.isPrimary) {
        // UE는 기본 커넥터에서 셋을 보지 않는다.
        hasPrimary_ = true;
        connector.isOptional = false;
        connector.isArray = false;
        connector.isAfterConstruction = false;
    }

#if ROCKS_WITH_EDITOR_DATA
    StringView description;
    if (!OptString(Member(settings, "Description"), description)) {
        return context_.CorruptRow(Row, text);
    }

    if (!description.IsEmpty()) {
        connector.description = Text::FromValue(description);
        if (connector.description.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const auto readRule = [&](JsonValue rule, usize) noexcept {
        return ReadRule(rule, text, ControlRigConnectorRule::NoParent, 0, connector.rules);
    };
    if (auto read = context_.ForEach(Member(element, "rules"), Row, text, readRule); !read) {
        return read;
    }
#endif

    return out_.TryPushBack(Move(connector));
}

Result<void> ExchangeRigConnectors::Finish(StringView rigType) noexcept {
    if (hasPrimary_) {
        return Result<void>::Success();
    }

    out_.Clear();
    return context_.WarnItem(exchange_rig_connectors::Row, rigType,
                             "the module has no primary connector, so it cannot be used as a "
                             "module; its connectors are not imported");
}

#if ROCKS_WITH_EDITOR_DATA

Result<void> ExchangeRigConnectors::ReadRule(JsonValue rule, StringView text, int32 parent,
                                             uint32 depth,
                                             Array<ControlRigConnectorRule>& out) noexcept {
    using namespace exchange_rig_connectors;
    StringView type;
    if (!ReadString(Member(rule, "type"), type)) {
        return context_.CorruptRow(Row, text);
    }

    const bool isGroup = type == AllRule || type == AnyRule;
    ControlRigConnectorRule read;
    read.parent = parent;
    bool isKnown = depth < MaxDepth && out.Size() < MaxRules;
    if (isGroup) {
        // 추출이 읽지 못한 규칙에는 경로만 있다. 아래의 ReadCondition도 같다.
        isKnown = isKnown && Member(rule, "children").IsValid();
        read.kind =
            type == AllRule ? ControlRigConnectorRuleKind::All : ControlRigConnectorRuleKind::Any;
    } else if (isKnown) {
        const auto found = ReadCondition(Member(rule, "properties"), type, text, read);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        // 이은 수의 규칙은 후보를 거르지 않아 다른 규칙과 묶지 못한다.
        isKnown = found.Value() && (read.kind != ControlRigConnectorRuleKind::Count ||
                                    parent == ControlRigConnectorRule::NoParent);
    }

    if (!isKnown) {
        return context_.WarnItem(Row, text,
                                 "a connection rule has no counterpart in Rocks and is not "
                                 "imported; the connector may offer other elements");
    }

    const usize index = out.Size();
    if (auto added = out.TryPushBack(read); !added || !isGroup) {
        return added;
    }

    const auto readChild = [&](JsonValue child, usize) noexcept {
        return ReadRule(child, text, static_cast<int32>(index), depth + 1, out);
    };
    if (auto done = context_.ForEach(Member(rule, "children"), Row, text, readChild); !done) {
        return done;
    }

    if (out.Size() == index + 1) {
        (void)out.TryPopBack();
    }

    return Result<void>::Success();
}

Result<bool> ExchangeRigConnectors::ReadCondition(JsonValue properties, StringView type,
                                                  StringView text,
                                                  ControlRigConnectorRule& out) noexcept {
    using namespace exchange_rig_connectors;
    using RuleKind = ControlRigConnectorRuleKind;
    if (!properties.IsValid()) {
        return Result<bool>::Success(false);
    }

    if (type == ChildRule) {
        out.kind = RuleKind::ChildOfPrimary;
        return Result<bool>::Success(true);
    }

    if (type == KindRule) {
        StringView kind;
        out.kind = RuleKind::Kind;
        const bool isRead = ReadString(Member(properties, "ElementType"), kind);
        return Result<bool>::Success(isRead && FindExchangeRigKind(kind, out.elementKind) &&
                                     out.elementKind != RigElementKind::Connector);
    }

    int32 minimum = 0;
    int32 maximum = 0;
    bool hasMinimum = false;
    bool hasMaximum = false;
    const Field tag[] = {{"Tag", out.tag}};
    const Field count[] = {
        {"MinNumConnections", minimum},
        {"MaxNumConnections", maximum},
        {"bMinEnabled", hasMinimum},
        {"bMaxEnabled", hasMaximum},
    };
    if (type != TagRule && type != CountRule) {
        return Result<bool>::Success(false);
    }

    ExchangeFieldReader reader = context_.MakeReader(Row, text);
    const auto read =
        type == TagRule ? reader.Read(properties, tag) : reader.Read(properties, count);
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    if (type == TagRule) {
        out.kind = RuleKind::Tag;
        return Result<bool>::Success(!out.tag.IsNone());
    }

    // Rocks에서 최대 0은 제한이 없다는 뜻이다. 하나도 잇지 못하게 하는 규칙은 적을 수 없다.
    out.kind = RuleKind::Count;
    if (hasMaximum && maximum <= 0) {
        return Result<bool>::Success(false);
    }

    out.minimum = hasMinimum && minimum > 0 ? static_cast<uint32>(minimum) : 0;
    out.maximum = hasMaximum ? static_cast<uint32>(maximum) : 0;
    return Result<bool>::Success(out.maximum == 0 || out.minimum <= out.maximum);
}

#endif

} // namespace rocks::exchange_detail
