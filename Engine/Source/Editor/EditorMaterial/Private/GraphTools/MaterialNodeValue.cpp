#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodeValue.h"

#include <Core/Move.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks::editor {

namespace {

using nodegraph::NodePropertyReader;
using nodegraph::NodePropertyWriter;

constexpr StringView NodeValueColorChannels[MaterialNodeValueChannels] = {"r", "g", "b", "a"};
constexpr StringView NodeValueVectorChannels[MaterialNodeValueChannels] = {"x", "y", "z", "w"};

// 값이 필드 하나의 구조체에 드는 모양이다.
struct NodeValueRecord {
    const TypeSchema* schema = nullptr;
    const StringView* channels = nullptr;
    bool isDouble = false;
};

// 필드마다 한 칸인 모양이면 schema가 null이다.
NodeValueRecord NodeValueRecordOf(MaterialNodeValueForm form) noexcept {
    switch (form) {
    case MaterialNodeValueForm::Color:
        return {&GeneratedType<LinearColor>::Schema(), NodeValueColorChannels};

    case MaterialNodeValueForm::Doubles:
        return {&GeneratedType<Vec4d>::Schema(), NodeValueVectorChannels, true};

    case MaterialNodeValueForm::Vector:
        return {&GeneratedType<Vec4>::Schema(), NodeValueVectorChannels};

    default:
        return {};
    }
}

} // namespace

Result<void> ReadMaterialNodeValue(NodePropertyReader& reader, const MaterialNodeValueFields& shape,
                                   MaterialNodeValue& out) noexcept {
    const auto store = [&out](usize channel, auto&& read) noexcept {
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        out.channels[channel] = static_cast<double>(read.Value());
        return Result<void>::Success();
    };

    if (const NodeValueRecord record = NodeValueRecordOf(shape.form); record.schema != nullptr) {
        auto nested = reader.OpenStruct(shape.fields[0], *record.schema);
        if (!nested) {
            return Result<void>::Failure(nested.Error());
        }

        const usize count =
            shape.ignoresAlpha ? MaterialNodeValueChannels - 1 : MaterialNodeValueChannels;
        for (usize index = 0; index < count; ++index) {
            const Result<void> stored =
                record.isDouble
                    ? store(index, nested.Value().ReadDouble(record.channels[index], 0.0))
                    : store(index, nested.Value().ReadFloat(record.channels[index], 0.0f));
            if (!stored) {
                return Result<void>::Failure(stored.Error());
            }
        }

        return Result<void>::Success();
    }

    for (usize index = 0; index < MaterialNodeValueChannels && !shape.fields[index].IsEmpty();
         ++index) {
        const Result<void> stored = shape.form == MaterialNodeValueForm::Bools
                                        ? store(index, reader.ReadBool(shape.fields[index], false))
                                        : store(index, reader.ReadFloat(shape.fields[index], 0.0f));
        if (!stored) {
            return Result<void>::Failure(stored.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> WriteMaterialNodeValue(Allocator& allocator, NodePropertyWriter& writer,
                                    const MaterialNodeValueFields& shape,
                                    const MaterialNodeValue& value) noexcept {
    if (const NodeValueRecord record = NodeValueRecordOf(shape.form); record.schema != nullptr) {
        NodePropertyWriter nested(allocator, *record.schema);
        for (usize index = 0; index < MaterialNodeValueChannels; ++index) {
            const Result<void> written =
                record.isDouble ? nested.WriteDouble(record.channels[index], value.channels[index])
                                : nested.WriteFloat(record.channels[index],
                                                    static_cast<float>(value.channels[index]));
            if (!written) {
                return Result<void>::Failure(written.Error());
            }
        }

        auto bytes = nested.Finish();
        return bytes ? writer.WriteRecord(shape.fields[0], *record.schema, bytes.Value().View())
                     : Result<void>::Failure(bytes.Error());
    }

    for (usize index = 0; index < MaterialNodeValueChannels && !shape.fields[index].IsEmpty();
         ++index) {
        const double channel = value.channels[index];
        const Result<void> written =
            shape.form == MaterialNodeValueForm::Bools
                ? writer.WriteBool(shape.fields[index], channel != 0.0)
                : writer.WriteFloat(shape.fields[index], static_cast<float>(channel));
        if (!written) {
            return Result<void>::Failure(written.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
