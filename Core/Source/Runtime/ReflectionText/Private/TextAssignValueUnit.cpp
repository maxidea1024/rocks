#include "TextAssignApplyInternal.h"

#include <Object/PathKey.h>
#include <Object/PropertyBagLayouts.h>

// 값 단위(상자)와 Registry 컨테이너 단위(준비 사본)에 대입 하나를 적용한다(리플렉션 B9i3c1·c3).
namespace rocks::reflection_text::detail {

Result<void> Apply::Run() noexcept {
    const bool readOnly = state.target.GetKind() != AssignmentTarget::Kind::Staged &&
                          (slot.flags & static_cast<uint32>(FieldFlags::ReadOnly)) != 0;
    // 값 단위의 ReadOnly 자리는 상자에 적용하고 호출 끝에 지금 값과 대조한다(리플렉션 B9i 리뷰
    // 반영). 컨테이너 단위(Registry 컨테이너)의 ReadOnly는 같은 값만 받고 그 밖은 바로 진단이다.
    const bool blocked = readOnly && !unit;
    const auto defer = [&]() noexcept -> Result<void> {
        readOnlyDeferred = true;
        return NoteReadOnly(state, *unit, path, path.steps.Size() - relative.steps.Size(), source);
    };

    const ValueKind fieldKind = slot.field->value.kind;
    switch (assignment.kind) {
    case AssignmentKind::Unset: {
        if (slot.part != TextSlotPart::Field || fieldKind != ValueKind::Optional) {
            return Diagnostic(TextDiagnosticCode::InvalidValue,
                              "only an Optional property can be unset");
        }

        if (blocked) {
            return Diagnostic(TextDiagnosticCode::ReadOnly, "property is read-only");
        }

        if (readOnly) {
            if (auto noted = defer(); !noted) {
                return noted;
            }
        }

        Result<void> done = Result<void>::Success();
        if (slot.field->element.kind == ValueKind::Struct) {
            done = PathResetOptional(Registry(), Access(), Start(), relative, &failure);
        } else {
            FieldValue unset(state.allocator);
            unset.kind = slot.field->element.kind;
            unset.present = false;
            done = PathWrite(Registry(), Access(), Start(), relative, unset, nullptr, &failure);
        }

        return done ? Changed() : Failed(done.Error());
    }
    case AssignmentKind::Erase: {
        if (slot.part == TextSlotPart::Field) {
            return Diagnostic(TextDiagnosticCode::InvalidValue,
                              "erase needs a key or an element index");
        }

        if (blocked) {
            return Diagnostic(TextDiagnosticCode::ReadOnly, "property is read-only");
        }

        if (readOnly) {
            if (auto noted = defer(); !noted) {
                return noted;
            }
        }

        auto done =
            slot.part == TextSlotPart::Element
                ? PathRemoveElement(Registry(), Access(), Start(), relative, nullptr, &failure)
                : PathEraseKey(Registry(), Access(), Start(), relative, nullptr, &failure);
        return done ? Changed() : Failed(done.Error());
    }
    case AssignmentKind::Set:
        break;
    default:
        return Diagnostic(TextDiagnosticCode::InvalidValue, "unknown assignment kind");
    }

    if (slot.part == TextSlotPart::SetElement) {
        // Set 원소 자리는 값이 없다: 빈 값이 원소 넣기다.
        if (!assignment.value.IsEmpty()) {
            return Diagnostic(TextDiagnosticCode::InvalidValue, "a Set element takes no value");
        }

        if (blocked) {
            return Diagnostic(TextDiagnosticCode::ReadOnly, "property is read-only");
        }

        if (readOnly) {
            if (auto noted = defer(); !noted) {
                return noted;
            }
        }

        auto inserted = PathInsertKey(Registry(), Access(), Start(), relative, &failure);
        return inserted ? Changed() : Failed(inserted.Error());
    }

    TextValue value(state.allocator);
    auto parsed = ReadAssignmentValue(state, slot, assignment, source, value);
    if (!parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    if (!parsed.Value()) {
        state.failed = true;
        return Result<void>::Success();
    }

    auto pinned = PinReferences(state, value, source, assignment.path, owner);
    if (!pinned || !pinned.Value()) {
        return pinned ? Result<void>::Success() : Result<void>::Failure(pinned.Error());
    }

    // 지금 값과 같으면 무동작이다(ReadOnly·Deprecated ClassRef의 같은 값 재대입 포함 — 목록·항목
    // 목록은 원소마다 비교한다, 리플렉션 B9i 리뷰 반영).
    bool same = false;
    if (value.shape == TextValueShape::Single) {
        FieldValue current(state.allocator);
        PropertyPathFailure readFailure;
        auto read = PathRead(Registry(), Access(), Start(), relative, current, &readFailure);
        if (!read && IsCallError(read.Error())) {
            return read;
        }

        same = read && SameValue(current, value.single);
    } else if (slot.part == TextSlotPart::Field &&
               (value.shape == TextValueShape::List || value.shape == TextValueShape::Entries ||
                value.shape == TextValueShape::Empty)) {
        auto compared = SameContents(state, Start(), relative, *slot.field, value);
        if (!compared) {
            return Result<void>::Failure(compared.Error());
        }

        same = compared.Value();
    }

    if (same) {
        return readOnly ? Result<void>::Success() : AddOverride(state, path);
    }

    if (blocked) {
        return Diagnostic(TextDiagnosticCode::ReadOnly, "property is read-only");
    }

    if (readOnly) {
        if (auto noted = defer(); !noted) {
            return noted;
        }
    }

    return RunSet(value);
}

Result<void> Apply::RunSet(TextValue& value) noexcept {
    const ValueKind fieldKind = slot.field->value.kind;
    switch (value.shape) {
    case TextValueShape::Single: {
        auto written =
            PathWrite(Registry(), Access(), Start(), relative, value.single, nullptr, &failure);
        return written ? Changed() : Failed(written.Error());
    }
    case TextValueShape::StructDefault:
        if (slot.part == TextSlotPart::MapValue) {
            auto inserted = PathInsertKey(Registry(), Access(), Start(), relative, &failure);
            return inserted ? Changed() : Failed(inserted.Error());
        }

        if (slot.part == TextSlotPart::Element) {
            if (fieldKind == ValueKind::StaticArray) {
                // 길이가 고정이라 지우고 넣을 수 없다: 원소 멤버마다 기본값으로 되돌린다.
                if (auto reset = ResetMembers(); !reset || state.failed) {
                    return reset;
                }

                return Changed();
            }

            // Array<struct> 원소: index가 길이면 끝에 기본 원소를 더하고(10.4절 `a[i]={}` — JSON
            // import의 원소 펼침도 이것이다, 리플렉션 B9i4), 작으면 그 자리를 지우고 기본 원소를
            // 넣는다.
            PathStep arraySteps[MaxPropertyPathSteps];
            const usize last = relative.steps.Size() - 1;
            for (usize index = 0; index <= last; ++index) {
                arraySteps[index] = relative.steps[index];
            }

            arraySteps[last].selector = PathSelector::None;
            arraySteps[last].index = 0;
            auto count = PathCount(
                Registry(), Access(), Start(),
                PropertyPath{Span<const PathStep>(arraySteps, last + 1), relative.keys}, &failure);
            if (!count) {
                return Failed(count.Error());
            }

            const bool append = relative.steps[last].index == count.Value();
            if (auto removed = append ? Result<void>::Success()
                                      : PathRemoveElement(Registry(), Access(), Start(), relative,
                                                          nullptr, &failure);
                !removed) {
                return Failed(removed.Error());
            }

            auto inserted =
                PathInsertElement(Registry(), Access(), Start(), relative, nullptr, &failure);
            return inserted ? Changed() : Failed(inserted.Error());
        }

        if (fieldKind == ValueKind::Optional) {
            auto made = PathEmplaceOptional(Registry(), Access(), Start(), relative, &failure);
            return made ? Changed() : Failed(made.Error());
        }

        if (auto reset = ResetStruct(); !reset || state.failed) {
            return reset;
        }

        return Changed();
    case TextValueShape::InstancedType: {
        // InstancedStruct 형 바꾸기·비우기(리플렉션 B9j).
        bool ready = false;
        if (auto prepared = PrepareContentSlot(ready); !prepared || !ready) {
            return prepared;
        }

        auto done = value.single.guid == Guid{}
                        ? PathClearInstanced(Registry(), Access(), Start(), relative, &failure)
                        : PathSetInstancedType(Registry(), Access(), Start(), relative,
                                               value.single.guid, &failure);
        return done ? Changed() : Failed(done.Error());
    }
    case TextValueShape::PropertyBag:
        return SetPropertyBag(value);
    case TextValueShape::List:
    case TextValueShape::Entries:
    case TextValueShape::Empty:
        if (fieldKind != ValueKind::Array && fieldKind != ValueKind::StaticArray &&
            fieldKind != ValueKind::Map && fieldKind != ValueKind::Set) {
            return Diagnostic(TextDiagnosticCode::InvalidValue, "value does not fit the property");
        }

        if (auto replaced = ReplaceContents(value); !replaced || state.failed) {
            return replaced;
        }

        return Changed();
    }

    return Diagnostic(TextDiagnosticCode::InvalidValue, "value does not fit the property");
}

Result<void> Apply::PrepareContentSlot(bool& ready) noexcept {
    // Map 값 자리는 항목이 없으면 빈 값을 먼저 넣고, Array 원소 자리는 index가 길이면 끝에 빈
    // 원소를 더한다(리플렉션 B9j — PropertyBag도 같다, B9n3b).
    ready = false;
    if (slot.part == TextSlotPart::MapValue) {
        auto present = PathContains(Registry(), Access(), Start(), relative, &failure);
        if (!present) {
            return Failed(present.Error());
        }

        if (!present.Value()) {
            auto inserted = PathInsertKey(Registry(), Access(), Start(), relative, &failure);
            if (!inserted) {
                return Failed(inserted.Error());
            }
        }
    } else if (slot.part == TextSlotPart::Element && slot.field->value.kind == ValueKind::Array) {
        PathStep arraySteps[MaxPropertyPathSteps];
        const usize last = relative.steps.Size() - 1;
        for (usize index = 0; index <= last; ++index) {
            arraySteps[index] = relative.steps[index];
        }

        arraySteps[last].selector = PathSelector::None;
        arraySteps[last].index = 0;
        auto count = PathCount(
            Registry(), Access(), Start(),
            PropertyPath{Span<const PathStep>(arraySteps, last + 1), relative.keys}, &failure);
        if (!count) {
            return Failed(count.Error());
        }

        if (relative.steps[last].index == count.Value()) {
            if (auto inserted =
                    PathInsertElement(Registry(), Access(), Start(), relative, nullptr, &failure);
                !inserted) {
                return Failed(inserted.Error());
            }
        }
    }

    ready = true;
    return Result<void>::Success();
}

Result<void> Apply::SetPropertyBag(const TextValue& value) noexcept {
    // PropertyBag 서술 바꾸기(리플렉션 B9n3b — Docs/Design/ReflectionExtensions.ko.md 28.5절):
    // 자리를 만들고, id가 0인 서술은 지금 묶음의 같은 이름(ASCII 대소문자 무시) 서술 id·없으면
    // 이름에서 만든 id로 정한 뒤 서술을 바꾸고, 값을 준 항목마다 멤버 경로(끝 단계 + 서술 id)로
    // 쓴다.
    bool ready = false;
    if (auto prepared = PrepareContentSlot(ready); !prepared || !ready) {
        return prepared;
    }

    const bool anyValue = [&value]() noexcept {
        for (const FieldValue& item : value.values) {
            if (item.present) {
                return true;
            }
        }

        return false;
    }();
    const usize depth = relative.steps.Size();
    if (anyValue && depth >= MaxPropertyPathSteps) {
        return Diagnostic(TextDiagnosticCode::InvalidValue,
                          "property bag is too deep to assign member values");
    }

    Array<PropertyBagPropertyDesc> current(state.allocator);
    if (auto read =
            PathReadPropertyBagDescs(Registry(), Access(), Start(), relative, current, &failure);
        !read) {
        return Failed(read.Error());
    }

    // id는 지역 사본에 정한다 — 입력 값은 이 대상의 현재 서술에 묶이지 않는다(같은 값을 다른
    // 자리·대상에 다시 적용할 수 있다).
    Array<PropertyBagPropertyDesc> descs(state.allocator);
    if (auto reserved = descs.TryReserve(value.descs.Size()); !reserved) {
        return Failed(reserved.Error());
    }

    for (const PropertyBagPropertyDesc& given : value.descs) {
        PropertyBagPropertyDesc desc(state.allocator);
        if (auto copied = desc.TryCopyFrom(given); !copied) {
            return Failed(copied.Error());
        }

        if (desc.id == Guid{}) {
            desc.id = PropertyBagLayouts::IdFromName(desc.name.View());
            for (const PropertyBagPropertyDesc& existing : current) {
                if (TextEqualsIgnoringCase(existing.name.View(), desc.name.View())) {
                    desc.id = existing.id;
                    break;
                }
            }
        }

        (void)descs.TryPushBack(Move(desc)); // 예약했다
    }

    if (auto set = PathSetPropertyBagDescs(Registry(), Access(), Start(), relative, descs.View(),
                                           nullptr, &failure);
        !set) {
        return Failed(set.Error());
    }

    if (anyValue) {
        PathStep memberSteps[MaxPropertyPathSteps];
        for (usize index = 0; index < depth; ++index) {
            memberSteps[index] = relative.steps[index];
        }

        const PropertyPath member{Span<const PathStep>(memberSteps, depth + 1), relative.keys};
        for (usize index = 0; index < value.descs.Size(); ++index) {
            if (index >= value.values.Size() || !value.values[index].present) {
                continue;
            }

            memberSteps[depth] = PathStep{descs[index].id};
            if (auto written = PathWrite(Registry(), Access(), Start(), member, value.values[index],
                                         nullptr, &failure);
                !written) {
                return Failed(written.Error());
            }
        }
    }

    return Changed();
}

Result<void> Apply::ResetStruct() noexcept {
    // 단위 자신이면 상자를 기본값으로, 안쪽 struct면 그 자리를 따로 떼어 기본값으로 바꿔 되돌린다.
    // 값 단위와 더한 StructRefArray 원소(블록이 시작 위치 — 리플렉션 B9i5)만 struct 자리를 가진다
    // (컨테이너 단위의 값은 참조다).
    const bool added = start.AddedElements() != nullptr;
    if (!box && !added) {
        return Diagnostic(TextDiagnosticCode::InvalidValue, "value does not fit the property");
    }

    if (box && relative.steps.Size() == 1) {
        return box->ResetToDefault();
    }

    // 더한 원소 블록 안의 참조 struct는 떼어 낼 수 없으므로(강한 참조는 복사할 수 없다) 멤버마다
    // 되돌린다.
    if (!box && added && !slot.structView.IsEmpty() && slot.structView.ContainsStrongReference()) {
        return ResetReferenceMembers(slot.structView, relative);
    }

    return ResetAt(relative);
}

Result<void> Apply::ResetReferenceMembers(StructView view, PropertyPath at) noexcept {
    const usize count = at.steps.Size();
    if (count >= MaxPropertyPathSteps) {
        return Diagnostic(TextDiagnosticCode::Unsupported, "this element cannot be reset");
    }

    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < count; ++index) {
        steps[index] = at.steps[index];
    }

    FieldValue none(state.allocator);
    none.kind = ValueKind::ObjectReference;
    FreshFailure fresh(state);
    const auto& members = view.Schema().fields;
    for (usize index = 0; index < members.Size(); ++index) {
        const FieldSchema& member = members[index];
        steps[count] = PathStep{};
        steps[count].fieldId = member.id;
        const PropertyPath memberPath{Span<const PathStep>(steps, count + 1), at.keys};
        if (member.value.kind == ValueKind::ObjectReference) {
            if (auto written =
                    PathWrite(Registry(), Access(), Start(), memberPath, none, nullptr, &failure);
                !written) {
                return Failed(written.Error());
            }

            continue;
        }

        if (member.value.kind == ValueKind::StaticArray &&
            member.element.kind == ValueKind::ObjectReference) {
            steps[count].selector = PathSelector::Index;
            for (uint32 element = 0; element < member.maxElements; ++element) {
                steps[count].index = element;
                if (auto written = PathWrite(Registry(), Access(), Start(), memberPath, none,
                                             nullptr, &failure);
                    !written) {
                    return Failed(written.Error());
                }
            }

            continue;
        }

        const StructView nested = view.FieldStruct(index);
        if (member.value.kind == ValueKind::Struct && !nested.IsEmpty() &&
            nested.ContainsStrongReference()) {
            if (auto reset = ResetReferenceMembers(nested, memberPath); !reset || state.failed) {
                return reset;
            }

            continue;
        }

        if (auto reset = ResetAt(memberPath); !reset || state.failed) {
            return reset;
        }
    }

    return Result<void>::Success();
}

Result<void> Apply::ResetAt(PropertyPath at) noexcept {
    DetachedValue inner(box ? box->GetAllocator() : *start.ValueAllocator());
    if (auto detached = PathDetach(Registry(), Access(), Start(), at, inner, &failure); !detached) {
        return Failed(detached.Error());
    }

    if (auto reset = inner.ResetToDefault(); !reset) {
        return Failed(reset.Error());
    }

    PreparedAttach attach;
    if (auto located =
            PathPrepareAttach(Registry(), Access(), Start(), at, inner, attach, &failure);
        !located) {
        return Failed(located.Error());
    }

    // 옛 값은 inner가 받아 이 함수를 나갈 때 반환한다.
    return attach.Publish();
}

Result<void> Apply::ResetMembers() noexcept {
    // 정적 배열의 struct 원소는 떼어 낼 수 없으므로(선택자가 있는 끝) 멤버마다 기본값으로 되돌린다.
    const StructView view = slot.structView;
    const usize count = relative.steps.Size();
    if ((!box && !start.AddedElements()) || view.IsEmpty() || count >= MaxPropertyPathSteps) {
        return Diagnostic(TextDiagnosticCode::Unsupported, "this element cannot be reset");
    }

    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < count; ++index) {
        steps[index] = relative.steps[index];
    }

    FreshFailure fresh(state);
    const auto& members = view.Schema().fields;
    for (usize index = 0; index < members.Size(); ++index) {
        steps[count] = PathStep{};
        steps[count].fieldId = members[index].id;
        if (auto reset =
                ResetAt(PropertyPath{Span<const PathStep>(steps, count + 1), relative.keys});
            !reset || state.failed) {
            return reset;
        }
    }

    return Result<void>::Success();
}

Result<void> Apply::ReplaceContents(const TextValue& value) noexcept {
    const ValueKind fieldKind = slot.field->value.kind;
    PathStep steps[MaxPropertyPathSteps];
    PathKey keys[MaxPropertyPathSteps];
    const usize stepCount = relative.steps.Size();
    const usize keyCount = relative.keys.Size();
    for (usize index = 0; index < stepCount; ++index) {
        steps[index] = relative.steps[index];
    }

    for (usize index = 0; index < keyCount; ++index) {
        keys[index] = relative.keys[index];
    }

    PathStep& last = steps[stepCount - 1];
    const PropertyPath element{Span<const PathStep>(steps, stepCount),
                               Span<const PathKey>(keys, keyCount)};
    const PropertyPath keyed{Span<const PathStep>(steps, stepCount),
                             Span<const PathKey>(keys, keyCount + 1)};
    if (fieldKind == ValueKind::StaticArray) {
        // 길이가 고정이라 원소마다 쓴다(원소 수는 ParseTextValue가 N과 대조했다).
        last.selector = PathSelector::Index;
        for (usize index = 0; index < value.elements.Size(); ++index) {
            last.index = static_cast<uint32>(index);
            if (auto written = PathWrite(Registry(), Access(), Start(), element,
                                         value.elements[index], nullptr, &failure);
                !written) {
                return Failed(written.Error());
            }
        }

        return Result<void>::Success();
    }

    if (auto cleared = PathClear(Registry(), Access(), Start(), relative, &failure); !cleared) {
        return Failed(cleared.Error());
    }

    if (fieldKind == ValueKind::Array) {
        last.selector = PathSelector::Index;
        for (usize index = 0; index < value.elements.Size(); ++index) {
            last.index = static_cast<uint32>(index);
            if (auto inserted = PathInsertElement(Registry(), Access(), Start(), element,
                                                  &value.elements[index], &failure);
                !inserted) {
                return Failed(inserted.Error());
            }
        }

        return Result<void>::Success();
    }

    // Set 원소·Map 항목은 키를 경로 key로 만들어 넣는다.
    Array<uint8> wire(state.allocator);
    last.selector = PathSelector::Key;
    last.index = static_cast<uint32>(keyCount);
    for (usize index = 0; index < value.elements.Size(); ++index) {
        wire.Clear();
        if (auto made = AppendKeyWire(state, value.elements[index], wire); !made) {
            return made;
        }

        keys[keyCount] = PathKey{value.elements[index].kind, wire.View()};
        Result<void> done = Result<void>::Success();
        if (fieldKind == ValueKind::Set) {
            auto inserted = PathInsertKey(Registry(), Access(), Start(), keyed, &failure);
            done = inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
        } else {
            done = PathWrite(Registry(), Access(), Start(), keyed, value.values[index], nullptr,
                             &failure);
        }

        if (!done) {
            return Failed(done.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::reflection_text::detail
