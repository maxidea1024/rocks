#include "PackedArrayMigration.h"

#include <Base/Checked.h>
#include <Object/ArrayFieldCodec.h>
#include <Platform/Memory.h>

namespace rocks::detail {
namespace {

// 원소 메모리가 입력 전체 byte 한도의 몇 배까지 되어도 되는지다(PackedStructArray.ko.md 4.4절).
constexpr uint64 MaxPackedInflation = 4;

// 메모리와 wire의 표현이 같아 그대로 복사하는 잎인지다. 값 검사가 없는 종류만이다(bool과 폭이 좁은
// 정수, enum은 멤버 함수로 읽는다). 대상은 little-endian이다(Base/Endian.h).
bool IsCopiedLeaf(ValueKind kind) noexcept {
    return kind == ValueKind::Float32 || kind == ValueKind::Float64 || kind == ValueKind::UInt32 ||
           kind == ValueKind::UInt64 || kind == ValueKind::Int64;
}

bool IsReferenceMember(const FieldSchema& member) noexcept {
    return member.value.kind == ValueKind::ObjectReference ||
           member.value.kind == ValueKind::WeakObjectReference;
}

// 작은 입력이 큰 할당을 일으키지 않게 원소 메모리를 입력 한도로 묶는다.
Result<void> CheckElementMemory(const PackedDecodeSpace& space, usize count,
                                usize elementBytes) noexcept {
    uint64 memory = 0;
    if (!TryMultiply(uint64{count}, uint64{elementBytes}, memory) ||
        memory / MaxPackedInflation > space.maxTotalBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return Result<void>::Success();
}

// 이관 콜백을 부르기 전에 원소 수와 원소 메모리를 본다. 누계에 더하는 것은 이관한 값을 읽을 때다.
Result<void> CheckBeforeMigration(FieldDecodeContext& context, usize count,
                                  usize elementBytes) noexcept {
    auto space = context.OpenPackedSpace();
    if (!space) {
        return Result<void>::Failure(space.Error());
    }

    if (count > space.Value().maxElements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return CheckElementMemory(space.Value(), count, elementBytes);
}

// 열마다 한 번 멤버 위치에 들어가 모든 원소를 처리한다. 붙어 있는 복사 열은 한 구간으로 모은다.
class PackedArrayDecoder {
public:
    PackedArrayDecoder(ConstructionContext* construction, ObjectHandle owner,
                       const PackedArrayTarget* target, usize stride,
                       const PackedRecordsReader& reader, FieldDecodeContext& context) noexcept
        : construction_(construction), owner_(owner), target_(target), stride_(stride),
          reader_(reader), context_(context), index_(context), validations_(context.Scratch()) {
    }

    Result<void> Run(StructView view) noexcept {
        const Span<const PackedRecordNode> nodes = reader_.Layout().Nodes();
        if (target_ != nullptr) {
            first_ = static_cast<uint8*>(target_->element(target_->array, 0));
        }

        if (auto decoded = Members(view, 0, static_cast<uint32>(nodes.Size()), 0); !decoded) {
            return decoded;
        }

        CopyPending();
        if (auto noted = NoteValidation(view, 0, target_ != nullptr); !noted) {
            return noted;
        }

        return Validate();
    }

private:
    // 적용한 struct 하나의 검증 hook이다. 안쪽 struct가 앞에 온다.
    struct Validation {
        Result<void> (*validate)(const void* value) noexcept;
        usize offset;
    };

    // 아직 복사하지 않은 구간이다. 행과 메모리 양쪽에서 이어지는 동안 늘린다.
    struct CopyRange {
        usize row = 0;
        usize memory = 0;
        usize bytes = 0;
    };

    uint8* Element(usize index) const noexcept {
        return target_->contiguous ? first_ + index * stride_
                                   : static_cast<uint8*>(target_->element(target_->array, index));
    }

    // [first, end) 노드를 view의 멤버로 해석한다. offset은 원소 안 이 struct의 위치다. 규칙과
    // 순서는 DecodeStructRecord와 같고 구성에 대해 한 번만 판정한다.
    Result<void> Members(StructView view, uint32 first, uint32 end, usize offset) noexcept {
        const TypeSchema& schema = view.Schema();
        const Span<const PackedRecordNode> nodes = reader_.Layout().Nodes();
        for (uint32 at = first; at < end; at = nodes[at].next) {
            const PackedRecordNode& node = nodes[at];
            const usize index = view.FieldIndex(node.field);
            if (index == StructView::NoField) {
                if (IsEditorOnlyFieldId(schema, node.field)) {
                    continue;
                }

                if (auto skipped = SkipUnknownField(context_, node.field); !skipped) {
                    return skipped;
                }

                continue;
            }

            const FieldSchema& member = schema.fields[index];
            if (HasFlag(member.flags, FieldFlags::Transient)) {
                if (auto skipped = SkipTransientField(context_, member.id); !skipped) {
                    return skipped;
                }

                continue;
            }

            // 참조도 U32로 저장하지만 묶음의 잎은 숫자다. 번호를 바꾸는 걷기가 잎을 보지 않으므로
            // tag가 같아도 참조로 읽지 않는다.
            if (IsReferenceMember(member)) {
                if (auto skipped = SkipFieldAsRetyped(context_, member.id, node.wireType);
                    !skipped) {
                    return skipped;
                }

                continue;
            }

            auto retyped = SkipRetypedField(context_, member, {node.field, node.wireType, {}});
            if (!retyped) {
                return Result<void>::Failure(retyped.Error());
            }

            if (retyped.Value()) {
                continue;
            }

            FieldScope scope(context_, member, schema.id, view.FieldEnum(index),
                             view.FieldStruct(index));
            if (context_.ExcludesCurrent()) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            const bool skipped = context_.SkipsCurrent();
            if (skipped && !context_.IsRecording()) {
                continue;
            }

            FieldSkipScope skip(context_, skipped);
            const bool placed = target_ != nullptr && !skipped;
            const RuntimeStructFieldOps& ops = view.FieldOps(index);
            auto decoded = node.wireType == PackedStructWire
                               ? Nested(view.FieldStruct(index), ops, at, offset, placed)
                               : Leaf(member, ops, node, offset, placed);
            if (!decoded) {
                return decoded;
            }
        }

        return Result<void>::Success();
    }

    // 중첩 struct 멤버 하나다(지금 위치가 그 멤버다).
    Result<void> Nested(StructView nested, const RuntimeStructFieldOps& ops, uint32 at,
                        usize offset, bool placed) noexcept {
        const PackedRecordNode& node = reader_.Layout().Nodes()[at];
        if (nested.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (nested.Schema().id != node.structure) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        // 건너뛰는 값은 어느 단계도 쓰지 않으므로 다른 버전의 구성을 지금 스키마로 판정하지 않는다.
        if (node.version != nested.Schema().version) {
            if (context_.Skipping()) {
                return Result<void>::Success();
            }

            if (auto accepted = AcceptStructVersion(nested, node.version); !accepted) {
                return accepted;
            }
        }

        if (context_.IsObservedStruct(node.structure)) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        usize inner = offset;
        if (!context_.Skipping() && ops.address == nullptr) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (placed) {
            inner = MemberOffset(ops, offset);
        }

        if (auto decoded = Members(nested, at + 1, node.next, inner); !decoded) {
            return decoded;
        }

        return NoteValidation(nested, inner, placed);
    }

    // 숫자 잎 하나를 모든 원소에서 읽는다(지금 위치가 그 멤버다).
    Result<void> Leaf(const FieldSchema& member, const RuntimeStructFieldOps& ops,
                      const PackedRecordNode& node, usize offset, bool placed) noexcept {
        if (ops.decode == nullptr) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        const usize bytes = PackedRecordLeafBytes(node.wireType);
        if (IsCopiedLeaf(member.value.kind) && ops.address != nullptr) {
            // 값 검사가 없으므로 검증만 할 때는 읽지 않는다.
            if (placed) {
                AddCopy(node.rowOffset, MemberOffset(ops, offset), bytes);
            }

            return Result<void>::Success();
        }

        for (uint32 index = 0; index < reader_.ItemCount(); ++index) {
            index_.SetNested(index);
            const FieldView value{node.field, node.wireType,
                                  reader_.Row(index).Slice(node.rowOffset, bytes)};
            void* place = placed ? Element(index) + offset : nullptr;
            if (auto decoded = ops.decode(ops, placed ? construction_ : nullptr, owner_, place,
                                          value, context_);
                !decoded) {
                return decoded;
            }
        }

        // 다음 구성 진단의 경로가 원소가 아니라 배열 필드가 되게 한다.
        index_.ClearNested();
        return Result<void>::Success();
    }

    // 지금 위치의 struct 버전이 지금보다 높으면 newerVersion 정책을 따른다. 낮은 버전은 이관한 뒤라
    // 오지 않는다.
    Result<void> AcceptStructVersion(StructView view, uint32 stored) noexcept {
        if (stored < view.Schema().version) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return AcceptNewerStruct(context_, stored);
    }

    // 첫 원소에서 잰 멤버 위치다. 네이티브 struct라 모든 원소에서 같다.
    usize MemberOffset(const RuntimeStructFieldOps& ops, usize offset) const noexcept {
        const uint8* address = static_cast<const uint8*>(ops.address(first_ + offset));
        return static_cast<usize>(address - first_);
    }

    void AddCopy(usize row, usize memory, usize bytes) noexcept {
        if (pending_.bytes != 0 && pending_.row + pending_.bytes == row &&
            pending_.memory + pending_.bytes == memory) {
            pending_.bytes += bytes;
            return;
        }

        CopyPending();
        pending_ = {row, memory, bytes};
    }

    void CopyPending() noexcept {
        const CopyRange range = pending_;
        pending_ = {};
        if (range.bytes == 0) {
            return;
        }

        const uint8* rows = reader_.Rows().Data();
        const usize rowBytes = reader_.Layout().RowBytes();
        if (target_->contiguous && range.bytes == stride_ && range.bytes == rowBytes) {
            platform::MemoryCopy(first_, rows, rowBytes * reader_.ItemCount());
            return;
        }

        for (usize index = 0; index < reader_.ItemCount(); ++index) {
            platform::MemoryCopy(Element(index) + range.memory, rows + index * rowBytes + range.row,
                                 range.bytes);
        }
    }

    Result<void> NoteValidation(StructView view, usize offset, bool placed) noexcept {
        if (!placed || construction_ == nullptr || view.StructOps().validate == nullptr) {
            return Result<void>::Success();
        }

        return validations_.TryPushBack(Validation{view.StructOps().validate, offset});
    }

    Result<void> Validate() const noexcept {
        if (validations_.IsEmpty()) {
            return Result<void>::Success();
        }

        for (usize index = 0; index < reader_.ItemCount(); ++index) {
            const uint8* element = Element(index);
            for (const Validation& validation : validations_) {
                if (auto checked = validation.validate(element + validation.offset); !checked) {
                    return Result<void>::Failure(ErrorCode::CorruptData);
                }
            }
        }

        return Result<void>::Success();
    }

    ConstructionContext* construction_;
    ObjectHandle owner_;
    const PackedArrayTarget* target_;
    usize stride_;
    const PackedRecordsReader& reader_;
    FieldDecodeContext& context_;
    ElementIndexScope index_;
    Array<Validation> validations_;
    uint8* first_ = nullptr;
    CopyRange pending_;
};

} // namespace

Result<OpenedPackedArray> OpenPackedArray(const FieldView& field,
                                          FieldDecodeContext& context) noexcept {
    const StructView view = context.Current()->structure;
    if (view.IsEmpty()) {
        return Result<OpenedPackedArray>::Failure(ErrorCode::Unsupported);
    }

    auto reader = context.OpenPackedRecords(field);
    if (!reader) {
        return Result<OpenedPackedArray>::Failure(reader.Error());
    }

    if (reader.Value().Layout().Structure() != view.Schema().id) {
        return Result<OpenedPackedArray>::Failure(ErrorCode::TypeMismatch);
    }

    OpenedPackedArray opened{Move(reader.Value()), {}};
    // 건너뛰는 배열은 어느 단계도 쓰지 않으므로 이관하지 않는다.
    if (!context.Skipping() && NeedsPackedMigration(view, opened.reader.Layout(), context)) {
        // 적용 단계는 이관하지 않고 보관본을 꺼낸다.
        if (context.IsRecording()) {
            if (auto checked =
                    CheckBeforeMigration(context, opened.reader.ItemCount(), view.StructOps().size);
                !checked) {
                return Result<OpenedPackedArray>::Failure(checked.Error());
            }
        }

        auto migrated = MigratePackedArray(view, opened.reader, context);
        if (!migrated) {
            return Result<OpenedPackedArray>::Failure(migrated.Error());
        }

        opened.migrated = migrated.Value();
    }

    return Result<OpenedPackedArray>::Success(Move(opened));
}

Result<void> DecodePackedArray(ConstructionContext* construction, ObjectHandle owner,
                               const PackedArrayTarget* target, usize elementBytes,
                               const PackedRecordsReader& reader,
                               FieldDecodeContext& context) noexcept {
    const StructView view = context.Current()->structure;
    const PackedRecordLayout& layout = reader.Layout();
    const TypeSchema& schema = view.Schema();
    if (layout.Structure() != schema.id) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    // 관찰은 원소마다 Record로 저장한 배열만 지원한다. 값을 빠뜨리지 않고 거부한다.
    if (context.IsObservedStruct(schema.id)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const usize count = reader.ItemCount();
    if (auto counted = context.AddFields(layout.Nodes().Size()); !counted) {
        return counted;
    }

    if (auto counted = context.AddElements(count); !counted) {
        return counted;
    }

    if (layout.Version() != schema.version) {
        // 다른 버전의 구성을 지금 스키마로 판정하지 않는다. 값은 쓰지 않으므로 형식만 본다.
        if (context.Skipping()) {
            return reader.CheckBools();
        }

        // 낮은 버전은 OpenPackedArray가 이관하므로 오지 않는다.
        if (layout.Version() < schema.version) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto accepted = AcceptNewerStruct(context, layout.Version()); !accepted) {
            return accepted;
        }
    }

    auto space = context.OpenPackedSpace();
    if (!space) {
        return Result<void>::Failure(space.Error());
    }

    if (auto checked = CheckElementMemory(space.Value(), count, elementBytes); !checked) {
        return checked;
    }

    if (target != nullptr) {
        if (auto resized = target->resize(target->array, construction, owner, count); !resized) {
            return resized;
        }
    }

    {
        PackedArrayDecoder decoder(construction, owner, target, view.StructOps().size, reader,
                                   context);
        if (auto decoded = decoder.Run(view); !decoded) {
            return decoded;
        }
    }

    return ReserveArrayApply(context, count, elementBytes, 0);
}

} // namespace rocks::detail
