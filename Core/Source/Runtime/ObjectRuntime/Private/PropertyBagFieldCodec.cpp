#include <Object/GeneratedFieldCodec.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayouts.h>
#include <Serialization/PropertyBagWire.h>

// PropertyBag 값 codec 구현이다(리플렉션 B9n — Docs/Design/ReflectionExtensions.ko.md 28.2·28.3절).
// 계약은 Object/PropertyBagFieldCodec.h다.
namespace rocks::detail {
namespace {

// 묶음 하나의 내용(버전 + 서술 + Record)을 쓴다. writer가 prefixed면 u64 길이를 둔다.
Result<void> BagCodecEncodeContent(const PropertyBag& source, ArchiveWriter& out,
                                   FieldEncodeContext& context, bool prefixed) noexcept {
    const PropertyBagLayout* layout = source.Layout();
    const Span<const PropertyBagPropertyDesc> descs =
        layout != nullptr ? layout->Descs() : Span<const PropertyBagPropertyDesc>{};
    const StructView view = layout != nullptr ? source.StructType().Struct() : StructView{};
    if (layout != nullptr) {
        // 묶음 struct 깊이(멤버 깊이 + 1)와 놓인 자리 깊이의 합이다(InstancedStruct와 같은 규칙).
        if (auto fits = CheckInstancedStructDepth(context.PositionDepth(), view); !fits) {
            return fits;
        }
    }

    auto writer = PropertyBagWireWriter::Begin(out, prefixed, PropertyBagFormatVersion,
                                               static_cast<uint32>(descs.Size()));
    if (!writer) {
        return Result<void>::Failure(writer.Error());
    }

    for (const PropertyBagPropertyDesc& desc : descs) {
        PropertyBagWireDesc wire;
        wire.id = desc.id;
        wire.name = desc.name.View();
        wire.valueType = static_cast<uint8>(desc.valueType);
        wire.valueTypeId = desc.valueTypeId;
        wire.container = static_cast<uint8>(desc.container);
        wire.keyType = static_cast<uint8>(desc.keyType);
        wire.keyTypeId = desc.keyTypeId;
        if (auto added = writer.Value().AddDesc(wire); !added) {
            return added;
        }
    }

    if (layout != nullptr) {
        InstancedContentScope content(context, view);
        auto record = EncodeStructRecord(view, source.Data(), out, context);
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        if (record.Value() != static_cast<uint32>(WireType::Record)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    return writer.Value().End();
}

// 1단계: 서술을 옮겨 배치를 열고 판정을 기록한 뒤 Record를 검증한다(계약은 헤더
// DecodePropertyBagField).
Result<void> BagCodecValidate(ObjectHandle owner, const PropertyBagWire& wire,
                              Span<const PropertyBagWireDesc> stored,
                              FieldDecodeContext& context) noexcept {
    if (wire.version != PropertyBagFormatVersion) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Array<PropertyBagPropertyDesc> descs(context.Scratch());
    auto computed = CopyPropertyBagWireDescs(context.Scratch(), stored, descs);
    if (!computed) {
        return Result<void>::Failure(computed.Error());
    }

    // 저장된 schema를 믿지 않는다(SRD12) — 서술에서 다시 계산한 배치 ID와 같아야 한다.
    const TypeId layoutId = computed.Value();
    if (!(layoutId == wire.schema)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    PropertyBagError reason = PropertyBagError::None;
    auto acquired = context.AcquirePropertyBagLayout(descs.View(), &reason);
    if (!acquired) {
        const ErrorCode error = acquired.Error();
        if (error == ErrorCode::NotFound && reason == PropertyBagError::TypeNotFound) {
            if (context.Policy().unknownStructType == UnknownStructTypePolicy::Reject) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            // 진단 없이 값을 비우지 않는다(직렬화기가 hook 없이 ReportAndClear를 주면 거부).
            if (!context.CanReport()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto reported = context.Report(FieldDiagnosticKind::UnknownStructType, 0, layoutId);
                !reported) {
                return reported;
            }

            return context.Skipping() ? Result<void>::Success()
                                      : context.CollectInstancedStruct(layoutId, TypeLease{});
        }

        return Result<void>::Failure(PropertyBagDescriptorViolation(error) ? ErrorCode::CorruptData
                                                                           : error);
    }

    const StructView view = acquired.Value().Struct();
    if (auto fits = CheckInstancedStructDepth(context.PositionDepth(), view); !fits) {
        return fits;
    }

    // 기록이 lease를 넘겨받아도 레코드는 그대로이므로 view는 이 함수 동안 유효하다.
    if (!context.Skipping()) {
        if (auto collected = context.CollectInstancedStruct(layoutId, Move(acquired.Value()));
            !collected) {
            return collected;
        }
    }

    InstancedContentScope scope(context, view);
    StructRecordSource source;
    source.record = wire.record;
    return DecodeStructValue(view, nullptr, owner, nullptr, source, context);
}

// 2단계: 1단계 판정대로 비우거나 그 배치 값 위에 Record를 적용한다.
Result<void> BagCodecApply(ConstructionContext& construction, ObjectHandle owner,
                           PropertyBag& target, const PropertyBagWire& wire,
                           FieldDecodeContext& context) noexcept {
    auto taken = context.TakeInstancedStruct(wire.schema);
    if (!taken) {
        return Result<void>::Failure(taken.Error());
    }

    if (!taken.Value().IsValid()) {
        target.Reset();
        return Result<void>::Success();
    }

    if (target.IsEmpty() || !(target.StructType().Id() == taken.Value().Id())) {
        if (auto made = target.EmplaceLayout(Move(taken.Value()), construction.ObjectAllocator());
            !made) {
            return made;
        }
    }

    const StructView view = target.StructType().Struct();
    InstancedContentScope scope(context, view);
    StructRecordSource source;
    source.record = wire.record;
    return DecodeStructValue(view, &construction, owner, target.Data(), source, context);
}

// 묶음 하나를 읽어 해석한다(prefixed면 원소·Map 값 자리).
Result<void> BagCodecDecode(ConstructionContext* construction, ObjectHandle owner,
                            PropertyBag* target, ArchiveReader& in, bool prefixed,
                            FieldDecodeContext& context) noexcept {
    if (target && !construction) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = context.ReserveApply(1); !reserved) {
        return reserved;
    }

    // 1단계만 서술을 모은다(2단계는 형식만 다시 읽고 1단계 판정을 받는다).
    Array<PropertyBagWireDesc> stored(context.Scratch());
    Array<PropertyBagWireDesc>* collect = construction ? nullptr : &stored;
    const auto maxDescs = static_cast<uint32>(MaxPropertyBagProperties);
    auto wire = prefixed ? ReadPropertyBagElement(in, maxDescs, collect)
                         : ReadPropertyBagField(in, maxDescs, collect);
    if (!wire) {
        return Result<void>::Failure(wire.Error());
    }

    if (wire.Value().IsEmpty()) {
        if (wire.Value().version != PropertyBagFormatVersion) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (target) {
            target->Reset();
        }

        return Result<void>::Success();
    }

    if (!construction) {
        return BagCodecValidate(owner, wire.Value(), stored.View(), context);
    }

    if (!target) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return BagCodecApply(*construction, owner, *target, wire.Value(), context);
}

} // namespace

Result<uint32> EncodePropertyBagField(const PropertyBag& source, ArchiveWriter& out,
                                      FieldEncodeContext& context) noexcept {
    if (auto written = BagCodecEncodeContent(source, out, context, false); !written) {
        return Result<uint32>::Failure(written.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(WireType::PropertyBag));
}

Result<void> EncodePropertyBagElement(const PropertyBag& source, ArchiveWriter& out,
                                      FieldEncodeContext& context) noexcept {
    return BagCodecEncodeContent(source, out, context, true);
}

Result<void> DecodePropertyBagField(ConstructionContext* construction, ObjectHandle owner,
                                    PropertyBag* target, const FieldView& field,
                                    FieldDecodeContext& context) noexcept {
    if (field.wireType != static_cast<uint32>(WireType::PropertyBag)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto opened = context.OpenValue(field);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    return BagCodecDecode(construction, owner, target, opened.Value(), false, context);
}

Result<void> DecodePropertyBagElement(ConstructionContext* construction, ObjectHandle owner,
                                      PropertyBag* target, ArchiveReader& elements,
                                      FieldDecodeContext& context) noexcept {
    return BagCodecDecode(construction, owner, target, elements, true, context);
}

Result<TypeId> CopyPropertyBagWireDescs(Allocator& scratch, Span<const PropertyBagWireDesc> stored,
                                        Array<PropertyBagPropertyDesc>& descs) noexcept {
    if (descs.Size() != 0) {
        return Result<TypeId>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = descs.TryReserve(stored.Size()); !reserved) {
        return Result<TypeId>::Failure(reserved.Error());
    }

    for (const PropertyBagWireDesc& wireDesc : stored) {
        PropertyBagPropertyDesc desc(scratch);
        if (auto named = desc.name.TryAssign(wireDesc.name); !named) {
            return Result<TypeId>::Failure(named.Error());
        }

        desc.id = wireDesc.id;
        desc.valueType = static_cast<PropertyBagPropertyType>(wireDesc.valueType);
        desc.valueTypeId = wireDesc.valueTypeId;
        desc.container = static_cast<PropertyBagContainerType>(wireDesc.container);
        desc.keyType = static_cast<PropertyBagPropertyType>(wireDesc.keyType);
        desc.keyTypeId = wireDesc.keyTypeId;
        if (auto pushed = descs.TryPushBack(Move(desc)); !pushed) {
            return Result<TypeId>::Failure(pushed.Error());
        }
    }

    return Result<TypeId>::Success(PropertyBagLayouts::TypeIdOf(descs.View()));
}

} // namespace rocks::detail
