#include "ControlRigNodeSettings.h"

#include <AnimationGraph/Nodes/AnimationNamedRows.h>
#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
#include <ControlRigAnimation/AnimationRigControlPin.generated.h>
#include <ControlRigAnimation/AnimationRigControlPin.h>
#include <ControlRigAnimation/AnimationRigEventRow.generated.h>
#include <ControlRigAnimation/AnimationRigEventRow.h>
#include <ControlRigAnimation/AnimationRigVariablePin.generated.h>
#include <ControlRigAnimation/AnimationRigVariablePin.h>
#include <ControlRigAnimation/ControlRigNodeKeys.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>

namespace rocks {

namespace control_rig_node_settings {

using nodegraph::NodePropertyList;
using nodegraph::NodePropertyReader;

inline constexpr uint32 MostPins = 3;
// 자세 입력과 출력, 가중이다.
inline constexpr uint32 OtherPins = 3;
static_assert(2 * MaxControlRigPins * MostPins + OtherPins <= AnimationNodePinList::MaxPins);

inline constexpr float DefaultWeight = 1.0f;
inline constexpr usize MaxListedBones = 1024;
inline constexpr uint32 ControlTypeCount = static_cast<uint32>(RigControlType::Transform) + 1;

Result<NodePropertyList> OpenRows(NodePropertyReader& properties, StringView field,
                                  const TypeSchema& row, uint32 limit) noexcept {
    auto rows = properties.OpenStructArray(field, row);
    if (rows && rows.Value().Count() > limit) {
        return Result<NodePropertyList>::Failure(ErrorCode::InvalidArgument);
    }

    return rows;
}

Result<NodePropertyList> OpenVariables(NodePropertyReader& properties) noexcept {
    return OpenRows(properties, "variables", GeneratedType<AnimationRigVariablePin>::Schema(),
                    MaxControlRigPins);
}

Result<NodePropertyList> OpenControls(NodePropertyReader& properties) noexcept {
    return OpenRows(properties, "controls", GeneratedType<AnimationRigControlPin>::Schema(),
                    MaxControlRigPins);
}

// 이름 밖의 칸이다.
Result<void> ReadFields(NodePropertyReader& properties, RigVariablePinSettings& out) noexcept {
    animation_nodes::AnimationPropertyFields fields(properties);
    fields.Enum("type", AnimationRigVariableTypeCount, out.type);
    fields.Bool("rebuildsRig", out.rebuildsRig);
    return fields.Finish();
}

Result<void> ReadFields(NodePropertyReader& properties, RigControlPinSettings& out) noexcept {
    animation_nodes::AnimationPropertyFields fields(properties);
    fields.Enum("type", ControlTypeCount, out.type);
    return fields.Finish();
}

// 줄마다 read(문맥, 번호, 값들)를 부른다.
template <typename T, typename Read>
Result<void> ReadRows(AnimationSettingsReader& reader, Result<NodePropertyList> opened,
                      Span<const T>& out, Read&& read) noexcept {
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto rows = reader.NewArray<T>(opened.Value().Count());
    if (!rows) {
        return Result<void>::Failure(rows.Error());
    }

    const Span<T> values = rows.Value();
    for (usize index = 0; index < values.Size(); ++index) {
        auto element = opened.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        AnimationSettingsReader nested = reader.Nested(element.Value());
        if (auto done = read(nested, index, values); !done) {
            return done;
        }
    }

    out = values;
    return Result<void>::Success();
}

// 핀을 내는 줄들이다. pinCount는 앞의 줄까지의 핀의 수다.
template <typename T>
Result<void> ReadPinRows(AnimationSettingsReader& reader, Result<NodePropertyList> opened,
                         uint32& pinCount, Span<const T>& out) noexcept {
    return ReadRows<T>(
        reader, Move(opened), out,
        [&](AnimationSettingsReader& row, usize index, Span<T> values) noexcept -> Result<void> {
            auto name = animation_nodes::ReadRowName(row, Span<const T>(values.Left(index)));
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            T& value = values[index];
            value.name = name.Value();
            if (auto read = ReadFields(row.Properties(), value); !read) {
                return read;
            }

            value.firstPin = pinCount;
            pinCount += RigPinCountOf(value.type);
            return Result<void>::Success();
        });
}

Result<void> ReadEvent(AnimationSettingsReader& row, usize index,
                       Span<RigEventSettings> values) noexcept {
    constexpr uint32 First = static_cast<uint32>(AnimationRigEventType::Forward);
    static_assert(First == static_cast<uint32>(RigEvent::Forward) &&
                  static_cast<uint32>(AnimationRigEventType::Named) ==
                      static_cast<uint32>(RigEvent::Named));
    uint32 event = First;
    animation_nodes::AnimationPropertyFields fields(row.Properties());
    fields.Count("event", First, RigEventCount - 1, event);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    RigEventSettings& value = values[index];
    value.event = static_cast<RigEvent>(event);
    if (value.event == RigEvent::Named) {
        auto name = row.ReadName("name");
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        value.name = name.Value();
        if (value.name.IsNone()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const RigEventSettings& earlier : values.Left(index)) {
        value.isRepeated =
            value.isRepeated || (earlier.event == value.event && earlier.name == value.name);
    }

    return Result<void>::Success();
}

Result<void> ReadEvents(AnimationSettingsReader& reader,
                        Span<const RigEventSettings>& out) noexcept {
    auto opened = OpenRows(reader.Properties(), "events",
                           GeneratedType<AnimationRigEventRow>::Schema(), MaxControlRigEvents);
    if (opened && opened.Value().Count() == 0) {
        auto forward = reader.NewArray<RigEventSettings>(1);
        if (!forward) {
            return Result<void>::Failure(forward.Error());
        }

        out = forward.Value();
        return Result<void>::Success();
    }

    return ReadRows<RigEventSettings>(reader, Move(opened), out, &ReadEvent);
}

// 빈 이름은 뺀다. 겹쳐도 된다.
Result<void> ReadBones(AnimationSettingsReader& reader, StringView field,
                       Span<const Name>& out) noexcept {
    // 프로그램을 만드는 동안만 쓰는 자리라 프로그램의 할당기를 쓰지 않는다.
    SystemAllocator scratch;
    Array<StringView> texts(scratch);
    if (auto read = reader.Properties().ReadTextArray(field, texts); !read) {
        return read;
    }

    if (texts.Size() > MaxListedBones) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto names = reader.NewArray<Name>(texts.Size());
    if (!names) {
        return Result<void>::Failure(names.Error());
    }

    usize count = 0;
    for (const StringView text : texts) {
        auto name = reader.InternName(text);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (!name.Value().IsNone()) {
            names.Value()[count++] = name.Value();
        }
    }

    out = names.Value().Left(count);
    return Result<void>::Success();
}

AnimationPinType PinTypeOf(AnimationRigVariableType type) noexcept {
    switch (type) {
    case AnimationRigVariableType::Bool:
        return AnimationPinType::Bool;
    case AnimationRigVariableType::Int:
        return AnimationPinType::Int;
    case AnimationRigVariableType::Float:
        return AnimationPinType::Float;
    case AnimationRigVariableType::Name:
        return AnimationPinType::Name;
    case AnimationRigVariableType::Vec2:
        return AnimationPinType::Vec2;
    case AnimationRigVariableType::Vec3:
    case AnimationRigVariableType::Rotator:
    case AnimationRigVariableType::Quaternion:
    case AnimationRigVariableType::Transform:
        break;
    }

    return AnimationPinType::Vec3;
}

AnimationPinType PinTypeOf(RigControlType type) noexcept {
    switch (type) {
    case RigControlType::Bool:
        return AnimationPinType::Bool;
    case RigControlType::Int:
        return AnimationPinType::Int;
    case RigControlType::Float:
    case RigControlType::ScaleFloat:
        return AnimationPinType::Float;
    case RigControlType::Vec2:
        return AnimationPinType::Vec2;
    case RigControlType::Position:
    case RigControlType::Scale:
    case RigControlType::Rotator:
    case RigControlType::Transform:
        break;
    }

    return AnimationPinType::Vec3;
}

// 잇지 않은 크기는 1이다.
AnimationValueSlot DefaultOf(AnimationRigVariableType) noexcept {
    return {};
}

AnimationValueSlot DefaultOf(RigControlType type) noexcept {
    switch (type) {
    case RigControlType::ScaleFloat:
        return AnimationValueSlot::FromFloat(1.0f);
    case RigControlType::Scale:
        return AnimationValueSlot::FromFloat(1.0f, 1.0f, 1.0f);
    default:
        return {};
    }
}

template <typename Type>
Result<void> AddPins(AnimationNodePinList& pins, StringView prefix, StringView name,
                     Type type) noexcept {
    auto key = pins.JoinText(prefix, name);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    if (type != Type::Transform) {
        return pins.Add(AnimationInputPin(key.Value(), PinTypeOf(type), DefaultOf(type)));
    }

    const struct {
        StringView suffix;
        AnimationValueSlot defaultValue;
    } parts[MostPins] = {
        {".Translation", {}},
        {".Rotation", {}},
        {".Scale", AnimationValueSlot::FromFloat(1.0f, 1.0f, 1.0f)},
    };
    for (const auto& part : parts) {
        auto partKey = pins.JoinText(key.Value(), part.suffix);
        if (!partKey) {
            return Result<void>::Failure(partKey.Error());
        }

        auto added =
            pins.Add(AnimationInputPin(partKey.Value(), AnimationPinType::Vec3, part.defaultValue));
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

template <typename T>
Result<void> DescribeRows(Result<NodePropertyList> rows, StringView prefix,
                          AnimationNodePinList& pins) noexcept {
    if (!rows) {
        return Result<void>::Failure(rows.Error());
    }

    for (usize index = 0; index < rows.Value().Count(); ++index) {
        auto name = animation_nodes::ReadPinRowName(rows.Value(), index);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (name.Value().IsEmpty()) {
            continue;
        }

        auto element = rows.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        T settings;
        if (auto read = ReadFields(element.Value(), settings); !read) {
            return read;
        }

        if (auto added = AddPins(pins, prefix, name.Value(), settings.type); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace control_rig_node_settings

Result<void> ReadControlRigNodeSettings(AnimationSettingsReader& reader,
                                        ControlRigNodeSettings& out) noexcept {
    using namespace control_rig_node_settings;
    auto rig = reader.ReadReference("rig", AnimationReferenceKind::NodeAsset);
    if (!rig) {
        return Result<void>::Failure(rig.Error());
    }

    out.rig = rig.Value();
    animation_nodes::AnimationPropertyFields fields(reader.Properties());
    fields.Bool("transfersPose", out.transfersPose);
    fields.Bool("transfersCurves", out.transfersCurves);
    fields.Bool("resetsToInitial", out.resetsToInitial);
    fields.Bool("usesMeshReferencePose", out.usesMeshReferencePose);
    animation_nodes::ReadMaxLod(fields, out.maxLod);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    if (auto read = animation_nodes::ReadWeight(reader, out.weight); !read) {
        return read;
    }

    if (auto read =
            ReadPinRows(reader, OpenVariables(reader.Properties()), out.pinCount, out.variables);
        !read) {
        return read;
    }

    if (auto read =
            ReadPinRows(reader, OpenControls(reader.Properties()), out.pinCount, out.controls);
        !read) {
        return read;
    }

    if (auto read = ReadEvents(reader, out.events); !read) {
        return read;
    }

    if (auto read = ReadBones(reader, "inputBones", out.inputBones); !read) {
        return read;
    }

    return ReadBones(reader, "outputBones", out.outputBones);
}

Result<void> DescribeControlRigPins(nodegraph::NodePropertyReader& properties,
                                    AnimationNodePinList& pins) noexcept {
    using namespace control_rig_node_settings;
    if (auto added = pins.Add(AnimationInputPin("Source", AnimationPinType::Pose)); !added) {
        return added;
    }

    auto described = animation_nodes::DescribeWeightPin(properties, DefaultWeight, pins);
    if (!described) {
        return described;
    }

    auto variables =
        DescribeRows<RigVariablePinSettings>(OpenVariables(properties), "Variable.", pins);
    if (!variables) {
        return variables;
    }

    return DescribeRows<RigControlPinSettings>(OpenControls(properties), "Control.", pins);
}

} // namespace rocks
