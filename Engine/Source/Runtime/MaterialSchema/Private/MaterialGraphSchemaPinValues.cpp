#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <MaterialSchema/MaterialGraphSchema.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialPinValue.generated.h>
#include <MaterialSchema/MaterialPinValue.h>
#include <MaterialSchema/MaterialPinValueReject.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

// 머티리얼 입력 핀 값 편집의 schema hook이다(Docs/Design/NodeGraph 11.4.7절 GD-V57).
namespace rocks::material {

namespace {

// MaterialPinValue 성분 필드 이름이다(성분 순서).
constexpr StringView MaterialPinValueFields[MaxMaterialPinDefaultComponents] = {"x", "y", "z", "w"};
constexpr StringView MaterialPinValueCountField = "componentCount";

// 핀 타입의 편집기 종류다.
nodegraph::GraphPinValueKind MaterialPinValueKindFor(nodegraph::PinTypeId type) noexcept {
    if (type >= MaterialPinTypeCount) {
        return nodegraph::GraphPinValueKind::None;
    }

    switch (static_cast<MaterialPinType>(type)) {
    case MaterialPinType::Numeric:
    case MaterialPinType::Float1:
    case MaterialPinType::Double1:
        return nodegraph::GraphPinValueKind::Float;
    case MaterialPinType::Float2:
    case MaterialPinType::Double2:
        return nodegraph::GraphPinValueKind::Vector2;
    case MaterialPinType::Float3:
    case MaterialPinType::Double3:
        return nodegraph::GraphPinValueKind::Vector3;
    case MaterialPinType::Float4:
    case MaterialPinType::Double4:
        return nodegraph::GraphPinValueKind::Vector4;
    case MaterialPinType::Int1:
    case MaterialPinType::UInt1:
        return nodegraph::GraphPinValueKind::Integer;
    case MaterialPinType::Bool:
        return nodegraph::GraphPinValueKind::Bool;
    default:
        return nodegraph::GraphPinValueKind::None;
    }
}

// 알파가 없는 색의 알파다(화면의 색 견본은 불투명하다).
constexpr double OpaquePinAlpha = 1.0;

// kind가 MaterialPinValue에 담는 성분 수다(Integer·Bool은 x 하나, Color는 핀 정의의 성분 수).
uint8 MaterialPinValueStoredCount(nodegraph::GraphPinValueKind kind,
                                  const MaterialPinDefault& defaults) noexcept {
    if (kind == nodegraph::GraphPinValueKind::Color) {
        return defaults.componentCount;
    }

    const uint32 count = nodegraph::GraphPinValueComponentCount(kind);
    return static_cast<uint8>(count == 0 ? 1 : count);
}

// float 성분 count개(count가 1이고 kind가 넓으면 펼침)를 kind의 중립 값으로 바꾼다.
nodegraph::GraphPinValue MaterialPinValueFromFloats(nodegraph::GraphPinValueKind kind,
                                                    const float* values, uint8 count) noexcept {
    nodegraph::GraphPinValue value;
    value.kind = kind;
    if (kind == nodegraph::GraphPinValueKind::Integer) {
        value.integer = static_cast<int64>(values[0]);
        return value;
    }

    if (kind == nodegraph::GraphPinValueKind::Bool) {
        value.boolean = values[0] != 0.0f;
        return value;
    }

    const uint32 components = nodegraph::GraphPinValueComponentCount(kind);
    for (uint32 index = 0; index < components; ++index) {
        const float source = index < count ? values[index] : (count == 1 ? values[0] : 0.0f);
        value.components[index] = static_cast<double>(source);
    }

    return value;
}

// 저장한 성분이 stored개인 kind의 중립 값이다. 알파를 담지 않는 색은 불투명하다.
nodegraph::GraphPinValue MaterialPinValueShown(nodegraph::GraphPinValueKind kind,
                                               const float* values, uint8 count,
                                               uint8 stored) noexcept {
    nodegraph::GraphPinValue value = MaterialPinValueFromFloats(kind, values, count);
    if (kind == nodegraph::GraphPinValueKind::Color && stored < MaterialPinColorAlphaComponents) {
        value.components[MaterialPinColorComponents] = OpaquePinAlpha;
    }

    return value;
}

} // namespace

Result<const MaterialPinDefinition*>
MaterialGraphSchema::FindInputDefinition(const nodegraph::GraphNode& node,
                                         Name pin) const noexcept {
    using Out = Result<const MaterialPinDefinition*>;
    const MaterialNodeDefinition* definition = catalog_.Find(node.type);
    if (definition == nullptr) {
        return Out::Success(nullptr);
    }

    for (const MaterialPinDefinition& entry : definition->pins) {
        if (entry.direction != nodegraph::PinDirection::Input) {
            continue;
        }

        auto name = names_.TryFind(entry.key);
        if (!name) {
            if (name.Error() == ErrorCode::NotFound) {
                continue;
            }

            return Out::Failure(name.Error());
        }

        if (name.Value() == pin) {
            return Out::Success(&entry);
        }
    }

    return Out::Success(nullptr);
}

Result<nodegraph::GraphPinValueKind>
MaterialGraphSchema::ResolvePinValue(const nodegraph::GraphPinValueQuery& query,
                                     MaterialPinDefault& defaults) const noexcept {
    using Out = Result<nodegraph::GraphPinValueKind>;
    nodegraph::GraphPinValueKind kind = MaterialPinValueKindFor(query.type);
    if (query.node == nullptr || kind == nodegraph::GraphPinValueKind::None) {
        return Out::Success(nodegraph::GraphPinValueKind::None);
    }

    auto definition = FindInputDefinition(*query.node, query.pin);
    if (!definition) {
        return Out::Failure(definition.Error());
    }

    const MaterialPinDefinition* pin = definition.Value();
    if (pin == nullptr) {
        // 동적 핀·고아 핀은 타입 기준이다(기본값 0).
        defaults = MaterialPinDefault{};
        defaults.componentCount = MaterialPinValueStoredCount(kind, defaults);
        return Out::Success(kind);
    }

    if (HasPinFlag(pin->flags, MaterialPinFlags::HideValue) ||
        pin->defaultValue.componentCount == 0) {
        return Out::Success(nodegraph::GraphPinValueKind::None);
    }

    defaults = pin->defaultValue;
    if (static_cast<MaterialPinType>(query.type) == MaterialPinType::Numeric) {
        // Numeric 핀은 정의 기본값의 폭을 따른다(GD-V57).
        constexpr nodegraph::GraphPinValueKind ByCount[MaxMaterialPinDefaultComponents] = {
            nodegraph::GraphPinValueKind::Float, nodegraph::GraphPinValueKind::Vector2,
            nodegraph::GraphPinValueKind::Vector3, nodegraph::GraphPinValueKind::Vector4};
        kind = ByCount[defaults.componentCount - 1];
    }

    if (HasPinFlag(pin->flags, MaterialPinFlags::ColorValue)) {
        kind = nodegraph::GraphPinValueKind::Color;
    }

    return Out::Success(kind);
}

Result<void>
MaterialGraphSchema::DescribePinValue(const nodegraph::GraphPinValueQuery& query,
                                      nodegraph::GraphPinValueInfo& out) const noexcept {
    out.kind = nodegraph::GraphPinValueKind::None;
    MaterialPinDefault defaults;
    auto kind = ResolvePinValue(query, defaults);
    if (!kind) {
        return Result<void>::Failure(kind.Error());
    }

    if (kind.Value() == nodegraph::GraphPinValueKind::None) {
        return Result<void>::Success();
    }

    out.kind = kind.Value();
    out.defaultValue = MaterialPinValueShown(kind.Value(), defaults.values, defaults.componentCount,
                                             defaults.componentCount);
    out.useAlpha = defaults.componentCount == MaterialPinColorAlphaComponents;
    if (kind.Value() == nodegraph::GraphPinValueKind::Integer) {
        out.minValue = Optional<double>(-static_cast<double>(MaterialPinIntegerLimit));
        out.maxValue = Optional<double>(static_cast<double>(MaterialPinIntegerLimit));
    }

    return Result<void>::Success();
}

Result<void> MaterialGraphSchema::DecodePinValue(const nodegraph::GraphPinValueQuery& query,
                                                 Span<const uint8> record,
                                                 nodegraph::GraphPinValue& out) const noexcept {
    MaterialPinDefault defaults;
    auto resolved = ResolvePinValue(query, defaults);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    const nodegraph::GraphPinValueKind kind = resolved.Value();
    if (kind == nodegraph::GraphPinValueKind::None || query.allocator == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 읽기 오류는 할당 실패만 그대로 두고 나머지는 손상이다(GD-V51 — 화면은 미정 값을 보인다).
    auto corrupt = [](ErrorCode error) noexcept {
        return Result<void>::Failure(error == ErrorCode::OutOfMemory ? error
                                                                     : ErrorCode::CorruptData);
    };
    auto reader = nodegraph::NodePropertyReader::Open(*query.allocator, record,
                                                      GeneratedType<MaterialPinValue>::Schema());
    if (!reader) {
        return corrupt(reader.Error());
    }

    float values[MaxMaterialPinDefaultComponents] = {0.0f, 0.0f, 0.0f, 0.0f};
    for (usize index = 0; index < MaxMaterialPinDefaultComponents; ++index) {
        auto component = reader.Value().ReadFloat(MaterialPinValueFields[index], 0.0f);
        if (!component) {
            return corrupt(component.Error());
        }

        if (!math::IsFinite(component.Value())) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        values[index] = component.Value();
    }

    auto counted = reader.Value().ReadInteger(MaterialPinValueCountField, 1);
    if (!counted) {
        return corrupt(counted.Error());
    }

    const uint8 stored = MaterialPinValueStoredCount(kind, defaults);
    const int64 expected = stored;
    const int64 count = counted.Value();
    if (count != expected && !(count == 1 && expected > 1)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (kind == nodegraph::GraphPinValueKind::Integer) {
        if (values[0] > static_cast<float>(MaterialPinIntegerLimit) ||
            values[0] < -static_cast<float>(MaterialPinIntegerLimit) ||
            static_cast<float>(static_cast<int64>(values[0])) != values[0]) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    out = MaterialPinValueShown(kind, values, static_cast<uint8>(count), stored);
    return Result<void>::Success();
}

Result<void>
MaterialGraphSchema::EncodePinValue(const nodegraph::GraphPinValueQuery& query,
                                    const nodegraph::GraphPinValue& value, Array<uint8>& out,
                                    nodegraph::GraphPinValueReject& reject) const noexcept {
    MaterialPinDefault defaults;
    auto resolved = ResolvePinValue(query, defaults);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    const nodegraph::GraphPinValueKind kind = resolved.Value();
    if (kind == nodegraph::GraphPinValueKind::None || value.kind != kind ||
        query.allocator == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    float values[MaxMaterialPinDefaultComponents] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (kind == nodegraph::GraphPinValueKind::Integer) {
        if (value.integer > MaterialPinIntegerLimit || value.integer < -MaterialPinIntegerLimit) {
            reject.reasonCode = static_cast<uint32>(MaterialPinValueReject::IntegerOutOfRange);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        values[0] = static_cast<float>(value.integer);
    } else if (kind == nodegraph::GraphPinValueKind::Bool) {
        values[0] = value.boolean ? 1.0f : 0.0f;
    } else {
        const double limit = static_cast<double>(NumericLimits<float>::Max());
        const uint32 components = MaterialPinValueStoredCount(kind, defaults);
        for (uint32 index = 0; index < components; ++index) {
            if (value.components[index] > limit || value.components[index] < -limit) {
                reject.reasonCode = static_cast<uint32>(MaterialPinValueReject::FloatOutOfRange);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            values[index] = static_cast<float>(value.components[index]);
        }
    }

    nodegraph::NodePropertyWriter writer(*query.allocator,
                                         GeneratedType<MaterialPinValue>::Schema());
    for (usize index = 0; index < MaxMaterialPinDefaultComponents; ++index) {
        if (auto written = writer.WriteFloat(MaterialPinValueFields[index], values[index]);
            !written) {
            return written;
        }
    }

    if (auto written = writer.WriteInteger(MaterialPinValueCountField,
                                           MaterialPinValueStoredCount(kind, defaults));
        !written) {
        return written;
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    return out.TryAppend(bytes.Value().View());
}

StringView MaterialGraphSchema::PinValueRejectMessage(uint32 reasonCode) const noexcept {
    switch (static_cast<MaterialPinValueReject>(reasonCode)) {
    case MaterialPinValueReject::FloatOutOfRange:
        return "The value is outside the 32-bit float range";
    case MaterialPinValueReject::IntegerOutOfRange:
        return "Integer pin values must be between -16777216 and 16777216";
    default:
        return StringView();
    }
}

} // namespace rocks::material
