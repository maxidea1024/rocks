#include "AnimationCallPins.h"

#include <AnimationGraph/AnimationGraphValue.generated.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/Nodes/AnimationCallParameter.generated.h>
#include <AnimationGraph/Nodes/AnimationCallParameter.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphSignature.h>
#include <Core/Move.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

// 부르는 노드의 속성을 불린 그래프의 서명에 맞춘다(Docs/Design/AnimationGraph 19.2절).
namespace rocks {

namespace animation_call_pins {

// 서명에 있는 옛 입력을 앞에 두고 빠진 입력을 뒤에 붙인다.
Result<void> SyncInputs(nodegraph::NodePropertyReader& reader,
                        const AnimationGraphSignature& target, NamePool& names, Array<Name>& out,
                        bool& changed) noexcept {
    Array<StringView> texts(out.GetAllocator());
    if (auto read = reader.ReadTextArray(AnimationCallInputsField, texts); !read) {
        return read;
    }

    for (const StringView text : texts) {
        auto name = names.TryIntern(text);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (!target.inputs.Contains(name.Value()) || out.Contains(name.Value())) {
            changed = true;
            continue;
        }

        if (auto pushed = out.TryPushBack(name.Value()); !pushed) {
            return pushed;
        }
    }

    for (const Name name : target.inputs) {
        if (out.Contains(name)) {
            continue;
        }

        changed = true;
        if (auto pushed = out.TryPushBack(name); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> SyncParameters(nodegraph::NodePropertyReader& reader,
                            const AnimationGraphSignature& target, NamePool& names,
                            Array<AnimationCallValue>& out, bool& changed) noexcept {
    Array<AnimationCallValue> current(out.GetAllocator());
    if (auto read = ReadAnimationCallParameters(reader, names, current); !read) {
        return read;
    }

    for (const AnimationCallValue& parameter : current) {
        const AnimationCallValue* found =
            FindAnimationCallParameter(target.parameters.View(), parameter.name);
        if (found == nullptr || target.inputs.Contains(parameter.name) ||
            FindAnimationCallParameter(out.View(), parameter.name) != nullptr) {
            changed = true;
            continue;
        }

        changed = changed || parameter.type != found->type;
        if (auto pushed = out.TryPushBack(*found); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> WriteInputs(nodegraph::NodePropertyWriter& writer, const Array<Name>& inputs,
                         NamePool& names) noexcept {
    Allocator& allocator = inputs.GetAllocator();
    // 글자는 lease가 쥐고 있는 동안만 산다.
    Array<NameLease> leases(allocator);
    Array<StringView> texts(allocator);
    for (const Name input : inputs) {
        auto lease = names.Acquire(input);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (auto pushed = leases.TryPushBack(Move(lease.Value())); !pushed) {
            return pushed;
        }
    }

    for (const NameLease& lease : leases) {
        if (auto pushed = texts.TryPushBack(lease.View()); !pushed) {
            return pushed;
        }
    }

    return writer.WriteTextArray(AnimationCallInputsField, texts.View());
}

} // namespace animation_call_pins

Result<void> ReadAnimationCallParameters(nodegraph::NodePropertyReader& reader, NamePool& names,
                                         Array<AnimationCallValue>& out) noexcept {
    auto entries = reader.OpenStructArray(AnimationCallParametersField,
                                          GeneratedType<AnimationCallParameter>::Schema());
    if (!entries) {
        return Result<void>::Failure(entries.Error());
    }

    for (usize index = 0; index < entries.Value().Count(); ++index) {
        auto entry = entries.Value().Element(index);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        auto text = entry.Value().ReadText("name");
        auto type =
            entry.Value().ReadInteger("type", static_cast<int64>(AnimationValueType::Float));
        if (!text || !type) {
            return Result<void>::Failure(!text ? text.Error() : type.Error());
        }

        auto name = names.TryIntern(text.Value());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        const bool isKnown =
            type.Value() >= 0 && type.Value() < static_cast<int64>(AnimationValueTypeCount);
        const AnimationCallValue parameter{
            name.Value(),
            static_cast<AnimationValueType>(isKnown ? type.Value() : AnimationValueTypeCount)};
        if (auto pushed = out.TryPushBack(parameter); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> WriteAnimationCallParameters(nodegraph::NodePropertyWriter& writer,
                                          const Array<AnimationCallValue>& parameters,
                                          NamePool& names) noexcept {
    const TypeSchema& schema = GeneratedType<AnimationCallParameter>::Schema();
    Allocator& allocator = parameters.GetAllocator();
    Array<Array<uint8>> records(allocator);
    for (const AnimationCallValue& parameter : parameters) {
        auto lease = names.Acquire(parameter.name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        nodegraph::NodePropertyWriter entry(allocator, schema);
        if (auto written = entry.WriteText("name", lease.Value().View()); !written) {
            return written;
        }

        if (auto written = entry.WriteEnum("type", parameter.type); !written) {
            return written;
        }

        auto bytes = entry.Finish();
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        if (auto pushed = records.TryPushBack(Move(bytes.Value())); !pushed) {
            return pushed;
        }
    }

    return writer.WriteRecordArray(AnimationCallParametersField, schema, records.View());
}

const AnimationCallValue* FindAnimationCallParameter(Span<const AnimationCallValue> parameters,
                                                     Name name) noexcept {
    for (const AnimationCallValue& parameter : parameters) {
        if (parameter.name == name) {
            return &parameter;
        }
    }

    return nullptr;
}

Result<bool> SyncAnimationCallPins(const nodegraph::GraphNode& node,
                                   const AnimationGraphCatalog& catalog,
                                   const AnimationGraphSignature& signature, NamePool& names,
                                   Allocator& allocator, Array<uint8>& out) noexcept {
    using namespace animation_call_pins;
    using Synced = Result<bool>;
    out.Clear();
    const AnimationNodeType* type = catalog.Find(node.type);
    if (type == nullptr || type->kind != AnimationNodeKind::CallGraph) {
        return Synced::Failure(ErrorCode::InvalidArgument);
    }

    auto reader = OpenAnimationNodeProperties(*type, node.properties.bytes.View(), allocator);
    if (!reader) {
        return Synced::Failure(reader.Error());
    }

    bool changed = false;
    Array<Name> inputs(allocator);
    if (auto synced = SyncInputs(reader.Value(), signature, names, inputs, changed); !synced) {
        return Synced::Failure(synced.Error());
    }

    Array<AnimationCallValue> parameters(allocator);
    if (auto synced = SyncParameters(reader.Value(), signature, names, parameters, changed);
        !synced) {
        return Synced::Failure(synced.Error());
    }

    const StringView replaced[] = {AnimationCallInputsField, AnimationCallParametersField};
    nodegraph::NodePropertyWriter writer(allocator, type->properties());
    if (auto copied = writer.CopyFieldsExcept(reader.Value(), replaced); !copied) {
        return Synced::Failure(copied.Error());
    }

    if (auto written = WriteInputs(writer, inputs, names); !written) {
        return Synced::Failure(written.Error());
    }

    if (auto written = WriteAnimationCallParameters(writer, parameters, names); !written) {
        return Synced::Failure(written.Error());
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Synced::Failure(bytes.Error());
    }

    out = Move(bytes.Value());
    return Synced::Success(changed);
}

} // namespace rocks
