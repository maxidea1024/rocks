#include "SoundPatchPinDefault.h"

#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/WaveTableBank.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Object/NativeClass.h>
#include <Platform/PlatformMath.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundGraphCatalog.h>
#include <SoundGraphTools/SoundGraphSchema.h>

// 이어지지 않은 입력 핀의 값 편집이다(Docs/Design/AudioSystem 3.60a.6절). 저장 값은 컴파일러가 읽는
// SoundPinValue Record다.
namespace rocks::soundgraph {

namespace {

using nodegraph::GraphPinValue;
using nodegraph::GraphPinValueKind;

// SoundPinValue의 값 필드다.
constexpr StringView FloatField = "floatValue";
constexpr StringView IntField = "intValue";
constexpr StringView BoolField = "boolValue";
constexpr StringView TimeField = "timeValue";
constexpr StringView StringField = "stringValue";
constexpr StringView ClipField = "clipAsset";
constexpr StringView BankField = "waveTableBankAsset";

// EncodePinValue의 거부 사유다(0은 없음).
enum class PinValueReject : uint32 {
    None,
    FloatRange,
    IntegerRange,
    TimeRange
};

// 핀 타입의 편집기다. 배열은 편집기가 없다(UE도 핀에서 고치지 않는다).
GraphPinValueKind ValueKindOf(nodegraph::PinTypeId type) noexcept {
    if (type >= SoundPinTypeCount) {
        return GraphPinValueKind::None;
    }

    switch (static_cast<SoundPinType>(type)) {
    case SoundPinType::Float:
    case SoundPinType::Time:
        return GraphPinValueKind::Float;
    case SoundPinType::Int:
        return GraphPinValueKind::Integer;
    case SoundPinType::Bool:
        return GraphPinValueKind::Bool;
    case SoundPinType::String:
        return GraphPinValueKind::Text;
    case SoundPinType::Clip:
    case SoundPinType::WaveTableBank:
        return GraphPinValueKind::Asset;
    default:
        return GraphPinValueKind::None;
    }
}

// 값 필드에서 type의 값을 읽는다. 없는 필드는 0·빈 글이다. out.kind는 그대로 둔다.
Result<void> ReadValue(nodegraph::NodePropertyReader& reader, SoundPinType type,
                       GraphPinValue& out) noexcept {
    switch (type) {
    case SoundPinType::Float: {
        auto read = reader.ReadFloat(FloatField, 0.0f);
        out.components[0] = read ? static_cast<double>(read.Value()) : 0.0;
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }
    case SoundPinType::Time: {
        auto read = reader.ReadDouble(TimeField, 0.0);
        out.components[0] = read ? read.Value() : 0.0;
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }
    case SoundPinType::Int: {
        auto read = reader.ReadInteger(IntField, 0);
        out.integer = read ? read.Value() : 0;
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }
    case SoundPinType::Bool: {
        auto read = reader.ReadBool(BoolField, false);
        out.boolean = read && read.Value();
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }
    case SoundPinType::String: {
        auto read = reader.ReadText(StringField);
        out.text = read ? read.Value() : StringView();
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }
    case SoundPinType::Clip:
    case SoundPinType::WaveTableBank: {
        auto read = reader.ReadGuid(type == SoundPinType::Clip ? ClipField : BankField, Guid{});
        out.asset = read ? read.Value() : Guid{};
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }
    default:
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
}

void SetDefault(const SoundValue& value, GraphPinValue& out) noexcept {
    switch (value.type) {
    case SoundPinType::Float:
        out.components[0] = static_cast<double>(value.floatValue);
        break;
    case SoundPinType::Time:
        out.components[0] = value.timeValue;
        break;
    case SoundPinType::Int:
        out.integer = value.intValue;
        break;
    case SoundPinType::Bool:
        out.boolean = value.boolValue;
        break;
    default:
        // String과 에셋 입력의 설명 기본값은 늘 비었다.
        break;
    }
}

// 런타임 노드 입력의 설명 기본값이다(컴파일러가 이어지지 않은 핀에 쓰는 값과 같다).
Result<void> ReadRuntimeDefault(const SoundDocumentNodeType& type, StringView pin,
                                Allocator& allocator, GraphPinValue& out) noexcept {
    const SoundNodeType* runtime = FindSoundNodeType(type.runtimeId);
    // 핀 표가 커서 힙에 둔다.
    auto layout = UniquePtr<SoundNodeLayout>::TryMake(allocator);
    if (!layout) {
        return Result<void>::Failure(layout.Error());
    }

    if (runtime == nullptr || !runtime->describe(type.settings, *layout.Value())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SoundNodeLayout& pins = *layout.Value();
    for (uint32 at = 0; at < pins.inputCount; ++at) {
        if (pins.inputs[at].name == pin) {
            SetDefault(pins.inputs[at].defaultValue, out);
            break;
        }
    }

    return Result<void>::Success();
}

// Patch 노드 입력의 기본값 사본이다(RefreshSoundGraphPatchNodes가 Patch에서 옮겨 적는다).
Result<void> ReadPatchDefault(const nodegraph::GraphNode& node, StringView pin, SoundPinType type,
                              Allocator& allocator, GraphPinValue& out) noexcept {
    auto record = FindPatchPinDefault(node, pin, allocator);
    if (!record || record.Value().IsEmpty()) {
        return record ? Result<void>::Success() : Result<void>::Failure(record.Error());
    }

    auto reader = nodegraph::NodePropertyReader::Open(allocator, record.Value(),
                                                      GeneratedType<SoundPinValue>::Schema());
    return reader ? ReadValue(reader.Value(), type, out) : Result<void>::Failure(reader.Error());
}

} // namespace

Result<void> SoundGraphSchema::DescribePinValue(const nodegraph::GraphPinValueQuery& query,
                                                nodegraph::GraphPinValueInfo& out) const noexcept {
    const GraphPinValueKind kind = ValueKindOf(query.type);
    if (query.node == nullptr || kind == GraphPinValueKind::None) {
        return Result<void>::Success();
    }

    out.kind = kind;
    out.defaultValue.kind = kind;
    if (kind == GraphPinValueKind::Integer) {
        out.minValue = static_cast<double>(NumericLimits<int32>::Min());
        out.maxValue = static_cast<double>(NumericLimits<int32>::Max());
    }

    if (kind == GraphPinValueKind::Asset) {
        out.assetType = static_cast<SoundPinType>(query.type) == SoundPinType::Clip
                            ? ObjectTypeIdOf<SoundClip>()
                            : ObjectTypeIdOf<WaveTableBank>();
    }

    // 고아 핀은 타입의 0이다(읽기 전용).
    const SoundDocumentNodeType* type = catalog_.Find(query.node->type);
    if (query.descriptor == nullptr || type == nullptr) {
        return Result<void>::Success();
    }

    // 문서 핀의 표시 이름은 핀 이름 그대로다.
    const StringView pin = query.descriptor->displayName;
    if (type->role == SoundDocumentRole::Runtime) {
        return ReadRuntimeDefault(*type, pin, scratch_, out.defaultValue);
    }

    if (type->role == SoundDocumentRole::Patch) {
        return ReadPatchDefault(*query.node, pin, static_cast<SoundPinType>(query.type), scratch_,
                                out.defaultValue);
    }

    // 변수 Set과 값 출력은 0이다.
    return Result<void>::Success();
}

Result<void> SoundGraphSchema::DecodePinValue(const nodegraph::GraphPinValueQuery& query,
                                              Span<const uint8> record,
                                              GraphPinValue& out) const noexcept {
    const GraphPinValueKind kind = ValueKindOf(query.type);
    if (kind == GraphPinValueKind::None || query.allocator == nullptr) {
        return Result<void>::Failure(kind == GraphPinValueKind::None ? ErrorCode::Unsupported
                                                                     : ErrorCode::InvalidArgument);
    }

    out.kind = kind;
    auto reader = nodegraph::NodePropertyReader::Open(*query.allocator, record,
                                                      GeneratedType<SoundPinValue>::Schema());
    Result<void> read = reader
                            ? ReadValue(reader.Value(), static_cast<SoundPinType>(query.type), out)
                            : Result<void>::Failure(reader.Error());
    if (!read && read.Error() != ErrorCode::OutOfMemory) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return read;
}

Result<void>
SoundGraphSchema::EncodePinValue(const nodegraph::GraphPinValueQuery& query,
                                 const GraphPinValue& value, Array<uint8>& out,
                                 nodegraph::GraphPinValueReject& reject) const noexcept {
    const GraphPinValueKind kind = ValueKindOf(query.type);
    if (kind == GraphPinValueKind::None) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (query.allocator == nullptr || value.kind != kind) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto refuse = [&reject](PinValueReject reason) noexcept {
        reject.reasonCode = static_cast<uint32>(reason);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };
    nodegraph::NodePropertyWriter writer(*query.allocator, GeneratedType<SoundPinValue>::Schema());
    Result<void> written = Result<void>::Success();
    switch (static_cast<SoundPinType>(query.type)) {
    case SoundPinType::Float:
        // NaN도 막게 범위 안인지를 본다.
        if (!(math::Abs(value.components[0]) <= static_cast<double>(NumericLimits<float>::Max()))) {
            return refuse(PinValueReject::FloatRange);
        }

        written = writer.WriteFloat(FloatField, static_cast<float>(value.components[0]));
        break;
    case SoundPinType::Time:
        if (!platform::PlatformMath::IsFinite(value.components[0])) {
            return refuse(PinValueReject::TimeRange);
        }

        written = writer.WriteDouble(TimeField, value.components[0]);
        break;
    case SoundPinType::Int:
        if (value.integer < NumericLimits<int32>::Min() ||
            value.integer > NumericLimits<int32>::Max()) {
            return refuse(PinValueReject::IntegerRange);
        }

        written = writer.WriteInteger(IntField, value.integer);
        break;
    case SoundPinType::Bool:
        written = writer.WriteBool(BoolField, value.boolean);
        break;
    case SoundPinType::Clip:
        written = writer.WriteGuid(ClipField, value.asset);
        break;
    case SoundPinType::WaveTableBank:
        written = writer.WriteGuid(BankField, value.asset);
        break;
    default:
        written = writer.WriteText(StringField, value.text);
        break;
    }

    if (!written) {
        return written;
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    // 결과의 allocator는 부르는 쪽 배열의 것이다.
    return out.TryAppend(bytes.Value().View());
}

StringView SoundGraphSchema::PinValueRejectMessage(uint32 reasonCode) const noexcept {
    switch (static_cast<PinValueReject>(reasonCode)) {
    case PinValueReject::FloatRange:
        return "The value is outside the range of a float";
    case PinValueReject::IntegerRange:
        return "The value is outside the range of a 32-bit integer";
    case PinValueReject::TimeRange:
        return "The value is not a finite time";
    default:
        return StringView();
    }
}

} // namespace rocks::soundgraph
