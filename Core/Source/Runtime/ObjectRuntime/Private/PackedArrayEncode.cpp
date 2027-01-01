#include <Object/ArrayFieldCodec.h>
#include <Serialization/PackedRecordsWriter.h>

#include "PackedArrayLeaf.h"

// 묶음 배열(WireType::PackedRecords) 쓰기다(Docs/Design/PackedStructArray.ko.md 4.1절).
namespace rocks::detail {
namespace {

// 원소를 차례로 쓴다. 메모리와 wire가 같은 구간은 이웃하는 동안 모아 한 번에 복사하고, 그 밖의 잎은
// 태그형과 같은 멤버 함수가 쓴다.
class PackedArrayEncoder {
public:
    PackedArrayEncoder(ArchiveWriter& out, FieldEncodeContext& context) noexcept
        : out_(out), context_(context), layout_(context.Scratch()), members_(context.Scratch()) {
    }

    // 첫 원소로 구성을 만든다. 이 저장에서 빠지는 멤버가 있으면 거짓이다.
    Result<bool> Describe(StructView view, const uint8* first) noexcept {
        if (auto begun = layout_.Begin(view.Schema().id, view.Schema().version); !begun) {
            return Result<bool>::Failure(begun.Error());
        }

        auto described = DescribeMembers(view, first, 0);
        if (!described || !described.Value()) {
            return described;
        }

        if (auto finished = layout_.Finish(); !finished) {
            return Result<bool>::Failure(finished.Error());
        }

        return Result<bool>::Success(true);
    }

    Result<void> Write(StructView view, const uint8* first, usize count, usize stride) noexcept {
        if (auto counted = context_.AddFields(members_.Size()); !counted) {
            return counted;
        }

        if (auto counted = context_.AddElements(count); !counted) {
            return counted;
        }

        auto packed =
            PackedRecordsWriter::Begin(out_, layout_, static_cast<uint32>(count), MaxArrayElements,
                                       context_.NestedRecordLimits().archive.maxTotalBytes);
        if (!packed) {
            return Result<void>::Failure(packed.Error());
        }

        ElementIndexScope element(context_);
        const uint32 end = static_cast<uint32>(members_.Size());
        for (usize index = 0; index < count; ++index) {
            element.Set(static_cast<uint32>(index));
            const uint8* value = first + index * stride;
            if (auto written = WriteMembers(view, 0, end, value, value); !written) {
                return written;
            }
        }

        if (auto flushed = Flush(); !flushed) {
            return flushed;
        }

        return packed.Value().End();
    }

private:
    // 구성 노드 하나에 대응하는 멤버다. 노드 번호가 같다.
    struct Member {
        // 바깥 struct 스키마에서의 필드 번호다.
        uint32 field = 0;
        // 원소 시작에서 이 값까지의 byte다. 주소 함수가 없는 잎은 쓰지 않는다.
        usize offset = 0;
        // 아래가 모두 이웃한 복사 잎이면 원소 시작에서 그 구간까지와 구간의 크기다. 아니면 크기가
        // 0이다.
        usize copyOffset = 0;
        usize copyBytes = 0;
    };

    // element는 첫 원소, offset은 그 안에서 view가 가리키는 struct의 위치다.
    Result<bool> DescribeMembers(StructView view, const uint8* element, usize offset) noexcept {
        const TypeSchema& schema = view.Schema();
        for (usize index = 0; index < schema.fields.Size(); ++index) {
            const FieldSchema& member = schema.fields[index];
            const StructView nested = view.FieldStruct(index);
            FieldScope scope(context_, member, schema.id, view.FieldEnum(index), nested);
            if (context_.ExcludesCurrent()) {
                return Result<bool>::Success(false);
            }

            Member described;
            described.field = static_cast<uint32>(index);
            const RuntimeStructFieldOps& ops = view.FieldOps(index);
            if (ops.address != nullptr) {
                // 읽기만 한다. 주소 함수가 적용에도 쓰여 const가 아닌 포인터를 받는다.
                const void* place = ops.address(const_cast<uint8*>(element) + offset);
                described.offset = static_cast<usize>(static_cast<const uint8*>(place) - element);
            }

            if (member.value.kind == ValueKind::Struct) {
                if (nested.IsEmpty() || ops.address == nullptr) {
                    return Result<bool>::Failure(ErrorCode::Unsupported);
                }

                auto written = DescribeStruct(member, nested, element, described);
                if (!written || !written.Value()) {
                    return written;
                }

                continue;
            }

            if (ops.encode == nullptr) {
                return Result<bool>::Failure(ErrorCode::Unsupported);
            }

            auto wire = FieldWireType(member, context_.ReferenceWireType());
            if (!wire) {
                return Result<bool>::Failure(wire.Error());
            }

            if (IsCopiedLeaf(member.value.kind) && ops.address != nullptr) {
                described.copyOffset = described.offset;
                described.copyBytes = PackedRecordLeafBytes(wire.Value());
            }

            if (auto added = layout_.AddLeaf(member.id, wire.Value()); !added) {
                return Result<bool>::Failure(added.Error());
            }

            if (auto pushed = members_.TryPushBack(described); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }

        return Result<bool>::Success(true);
    }

    Result<bool> DescribeStruct(const FieldSchema& member, StructView nested, const uint8* element,
                                const Member& described) noexcept {
        const TypeSchema& schema = nested.Schema();
        if (auto begun = layout_.BeginStruct(member.id, schema.id, schema.version); !begun) {
            return Result<bool>::Failure(begun.Error());
        }

        const usize node = members_.Size();
        if (auto pushed = members_.TryPushBack(described); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        auto inner = DescribeMembers(nested, element, described.offset);
        if (!inner || !inner.Value()) {
            return inner;
        }

        if (auto ended = layout_.EndStruct(); !ended) {
            return Result<bool>::Failure(ended.Error());
        }

        // 자식이 모두 이웃한 복사 구간이면 이 struct도 한 구간이다.
        const Span<const PackedRecordNode> nodes = layout_.Nodes();
        const usize begin = members_[node + 1].copyOffset;
        usize bytes = 0;
        for (usize child = node + 1; child < nodes.Size(); child = nodes[child].next) {
            if (members_[child].copyBytes == 0 || members_[child].copyOffset != begin + bytes) {
                return Result<bool>::Success(true);
            }

            bytes += members_[child].copyBytes;
        }

        members_[node].copyOffset = begin;
        members_[node].copyBytes = bytes;
        return Result<bool>::Success(true);
    }

    // [first, end) 노드의 값을 쓴다. element는 원소, structure는 view가 가리키는 struct다.
    Result<void> WriteMembers(StructView view, uint32 first, uint32 end, const uint8* element,
                              const uint8* structure) noexcept {
        const Span<const PackedRecordNode> nodes = layout_.Nodes();
        for (uint32 at = first; at < end; at = nodes[at].next) {
            const Member& member = members_[at];
            if (member.copyBytes != 0) {
                if (auto copied = Copy(element + member.copyOffset, member.copyBytes); !copied) {
                    return copied;
                }

                continue;
            }

            const usize index = member.field;
            const StructView nested = view.FieldStruct(index);
            FieldScope scope(context_, view.Schema().fields[index], view.Schema().id,
                             view.FieldEnum(index), nested);
            if (nodes[at].childCount != 0) {
                if (auto written = WriteMembers(nested, at + 1, nodes[at].next, element,
                                                element + member.offset);
                    !written) {
                    return written;
                }

                continue;
            }

            if (auto flushed = Flush(); !flushed) {
                return flushed;
            }

            const RuntimeStructFieldOps& ops = view.FieldOps(index);
            auto wire = ops.encode(ops, structure, out_, context_);
            if (!wire) {
                return Result<void>::Failure(wire.Error());
            }

            if (wire.Value() != nodes[at].wireType) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }
        }

        return Result<void>::Success();
    }

    // 앞 구간과 이웃하면 늘리기만 한다. 원소 사이에 빈 byte가 없으면 배열 전체가 한 구간이 된다.
    Result<void> Copy(const uint8* data, usize bytes) noexcept {
        if (pendingBytes_ != 0 && pending_ + pendingBytes_ == data) {
            pendingBytes_ += bytes;
            return Result<void>::Success();
        }

        if (auto flushed = Flush(); !flushed) {
            return flushed;
        }

        pending_ = data;
        pendingBytes_ = bytes;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept {
        if (pendingBytes_ == 0) {
            return Result<void>::Success();
        }

        const Span<const uint8> range(pending_, pendingBytes_);
        pendingBytes_ = 0;
        return out_.WriteRaw(range);
    }

    ArchiveWriter& out_;
    FieldEncodeContext& context_;
    PackedRecordLayout layout_;
    Array<Member> members_;
    const uint8* pending_ = nullptr;
    usize pendingBytes_ = 0;
};

} // namespace

Result<bool> EncodePackedArray(const void* first, usize count, usize stride, ArchiveWriter& out,
                               FieldEncodeContext& context) noexcept {
    const StructView view = context.Current()->structure;
    if (view.IsEmpty() || first == nullptr || count == 0) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const uint8* elements = static_cast<const uint8*>(first);
    PackedArrayEncoder encoder(out, context);
    auto described = encoder.Describe(view, elements);
    if (!described || !described.Value()) {
        return described;
    }

    if (auto written = encoder.Write(view, elements, count, stride); !written) {
        return Result<bool>::Failure(written.Error());
    }

    context.NotePackedArray();
    return Result<bool>::Success(true);
}

} // namespace rocks::detail
