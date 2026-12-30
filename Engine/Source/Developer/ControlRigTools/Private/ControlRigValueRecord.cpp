#include <ControlRig/ControlRigValue.generated.h>
#include <ControlRigTools/ControlRigValueRecord.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks {

namespace {

constexpr StringView NumbersField = "numbers";
constexpr StringView NamesField = "names";

Result<void> FailToRead(ErrorCode error) noexcept {
    return Result<void>::Failure(error == ErrorCode::OutOfMemory ? error : ErrorCode::CorruptData);
}

} // namespace

Result<Array<uint8>> WriteControlRigValueRecord(Span<const double> numbers,
                                                Span<const StringView> names,
                                                Allocator& allocator) noexcept {
    using Written = Result<Array<uint8>>;
    nodegraph::NodePropertyWriter writer(allocator, GeneratedType<ControlRigValue>::Schema());
    if (!numbers.IsEmpty()) {
        if (auto written = writer.WriteDoubleArray(NumbersField, numbers); !written) {
            return Written::Failure(written.Error());
        }
    }

    if (!names.IsEmpty()) {
        if (auto written = writer.WriteTextArray(NamesField, names); !written) {
            return Written::Failure(written.Error());
        }
    }

    return writer.Finish();
}

Result<void> ReadControlRigValueRecord(Span<const uint8> record, Allocator& scratch,
                                       Array<double>& numbers, Array<StringView>& names) noexcept {
    auto reader = nodegraph::NodePropertyReader::Open(scratch, record,
                                                      GeneratedType<ControlRigValue>::Schema());
    if (!reader) {
        return FailToRead(reader.Error());
    }

    if (auto read = reader.Value().ReadDoubleArray(NumbersField, numbers); !read) {
        return FailToRead(read.Error());
    }

    if (auto read = reader.Value().ReadTextArray(NamesField, names); !read) {
        return FailToRead(read.Error());
    }

    return Result<void>::Success();
}

Result<void> ReadControlRigValueRecord(Span<const uint8> record, NamePool& pool, Allocator& scratch,
                                       ControlRigValue& out) noexcept {
    out.numbers.Clear();
    out.names.Clear();
    Array<StringView> texts(scratch);
    if (auto read = ReadControlRigValueRecord(record, scratch, out.numbers, texts); !read) {
        return read;
    }

    for (const StringView text : texts) {
        Name name;
        if (!text.IsEmpty()) {
            auto interned = pool.TryIntern(text);
            if (!interned) {
                return FailToRead(interned.Error());
            }

            name = interned.Value();
        }

        if (auto pushed = out.names.TryPushBack(name); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
