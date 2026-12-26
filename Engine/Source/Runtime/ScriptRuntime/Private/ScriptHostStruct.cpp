#include <ScriptRuntime/ScriptHost.h>

#include "ScriptMath.h"
#include "ScriptTagValues.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/Name.h>
#include <Object/FunctionCall.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <SparksVm/Vm.h>

// ScriptHost의 엔진 struct 배치·값 그림·NEWS 기본값이다(Docs/Design/ScriptRuntime/README.ko.md 12절
// EI2f5b): struct 스키마로 멤버 배치(bank·slot·절대 위치)를 만들고, 값은 경로로 읽어
// 그림(Scalar·Ref slot과 Buf 자식 묘사)에 둔 뒤 VM 버퍼로 만든다. 기본값 그림은 struct 타입마다 한
// 번 만든다.
namespace rocks {

namespace {

constexpr LogCategory LogScriptHostStruct{"ScriptHost"};

constexpr uint8 StructScalarBank = 0;
constexpr uint8 StructRefBank = 1;
// host 값 멤버 변환의 원인 로그 이름이다(23장 27.15절 g5b-D3).
constexpr StringView HostValueMemberLabel = "a script struct member";
// Soft·Class 멤버 slot 변환의 원인 로그 이름이다.
constexpr StringView StructMemberLabel = "a struct member";
constexpr uint8 StructBufBank = 2;
// Name 멤버는 Sparks에 보이지 않고 값만 지나간다(39절): domain, id, displayId, 번호와 종류.
constexpr uint8 StructNameSlots = 4;
constexpr uint32 NameKindShift = 32;

void SlotsFromName(const Name& name, uint64* slots) noexcept {
    slots[0] = name.domain;
    slots[1] = name.id;
    slots[2] = name.displayId;
    slots[3] = uint64(name.number) | (uint64(name.kind) << NameKindShift);
}

// 이름의 꼴이 아니면 거짓이다. 어느 pool의 것인지는 엔진의 필드 쓰기가 본다.
bool NameFromSlots(const uint64* slots, Name& out) noexcept {
    const uint64 kind = slots[3] >> NameKindShift;
    if (kind > uint64(NameKind::NoneDisplay)) {
        return false;
    }

    out.domain = slots[0];
    out.id = slots[1];
    out.displayId = slots[2];
    out.number = static_cast<uint32>(slots[3]);
    out.kind = static_cast<NameKind>(kind);
    return out.IsValid();
}

// 멤버 값 형식의 VM bank·slot 수다(컴파일러 IrBuilder Layout과 같다 — 링크가 대조한다). 대응이
// 없으면 거짓이다(배치에서 뺀다).
bool MemberShape(const ValueType& value, uint8& bank, uint8& slots) noexcept;

// Optional 멤버(단일 값 내부 — 수·enum·문자열·수학 미러)의 bank·slot 수다(12절 EI2f5e2, 23장
// 27.3절 g1-D1). 그 밖의 내부는 거짓이다(배치에서 뺀다).
bool OptionalMemberShape(const ValueType& element, uint8& bank, uint8& slots) noexcept {
    if (element.kind == ValueKind::Utf8String) {
        bank = StructBufBank;
        slots = 1;
        return true;
    }

    // 수학 미러 내부는 표지 + 성분 slot이다(컴파일러 IrBuilder::Layout의 Optional과 같다).
    if (element.kind == ValueKind::Struct) {
        const script_math::MathMirror* mirror = script_math::FindMathMirror(element.type);
        if (mirror == nullptr) {
            return false;
        }

        bank = StructScalarBank;
        slots = static_cast<uint8>(1 + mirror->slots);
        return true;
    }

    uint8 innerBank = 0;
    uint8 innerSlots = 0;
    if (element.kind == ValueKind::SoftObjectReference || element.kind == ValueKind::Optional ||
        element.kind == ValueKind::Name || !MemberShape(element, innerBank, innerSlots) ||
        innerBank != StructScalarBank) {
        return false;
    }

    bank = StructScalarBank;
    slots = static_cast<uint8>(1 + innerSlots);
    return true;
}

// 수학 Optional 멤버(`vec3?` 등)의 미러다(그 밖은 null — 23장 27.3절).
const script_math::MathMirror* OptionalMathMirror(const ValueType& value,
                                                  const ValueType& element) noexcept {
    return value.kind == ValueKind::Optional && element.kind == ValueKind::Struct
               ? script_math::FindMathMirror(element.type)
               : nullptr;
}

// Scalar Optional 멤버 창(표지 + 내부 slot count - 1개)의 표지를 본다: 0·1 밖이거나 0이 아닌 slot을
// 단 없음이면 거짓이다(Soft와 같은 규칙 — VM의 없음은 모든 slot 0).
bool OptionalSlotsValid(const uint64* slots, uint32 count, bool& present) noexcept {
    present = slots[0] == 1;
    bool valid = slots[0] <= 1;
    for (uint32 slot = 1; valid && !present && slot < count; ++slot) {
        valid = slots[slot] == 0;
    }

    return valid;
}

// 필드 하나의 배치다(Optional은 내부 형식으로 — 12절 EI2f5e2).
bool FieldShape(const FieldSchema& field, uint8& bank, uint8& slots) noexcept {
    return field.value.kind == ValueKind::Optional ? OptionalMemberShape(field.element, bank, slots)
                                                   : MemberShape(field.value, bank, slots);
}

bool MemberShape(const ValueType& value, uint8& bank, uint8& slots) noexcept {
    switch (value.kind) {
    case ValueKind::Bool:
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Float32:
    case ValueKind::Float64:
    case ValueKind::Enum:
        bank = StructScalarBank;
        slots = 1;
        return true;
    case ValueKind::ClassReference:
        // 엔진 struct의 ClassRef 멤버는 최상위 모양 `Class<T>?`다(23장 27.9절 g4c1-D3).
        bank = StructScalarBank;
        slots = ScriptOptionalClassSlots;
        return true;
    case ValueKind::SoftObjectReference:
        bank = StructScalarBank;
        slots = 3;
        return true;
    case ValueKind::Name:
        bank = StructScalarBank;
        slots = StructNameSlots;
        return true;
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
        bank = StructRefBank;
        slots = 1;
        return true;
    case ValueKind::Utf8String:
    case ValueKind::Text:
        bank = StructBufBank;
        slots = 1;
        return true;
    case ValueKind::Struct: {
        // 태그 저장 값은 언어 값이다(Tag `?<n>` Scalar 2, TagSet `zb1` Buf 1 — 18장 22.5절 a2-D2).
        if (const script_tags::TagValueKind tag = script_tags::TagValueOf(value);
            tag != script_tags::TagValueKind::None) {
            bank = tag == script_tags::TagValueKind::Tag ? StructScalarBank : StructBufBank;
            slots = tag == script_tags::TagValueKind::Tag ? uint8(script_tags::TagSlots) : 1;
            return true;
        }

        const script_math::MathMirror* mirror = script_math::FindMathMirror(value.type);
        bank = mirror != nullptr ? StructScalarBank : StructBufBank;
        slots = mirror != nullptr ? mirror->slots : 1;
        return true;
    }
    default:
        return false;
    }
}

} // namespace

Result<usize> ScriptHost::StructLayoutIndex(TypeId type) noexcept {
    for (usize index = 0; index < structLayouts_.Size(); ++index) {
        if (structLayouts_[index].type == type && !structLayouts_[index].retired &&
            !structLayouts_[index].superseded) {
            return Result<usize>::Success(index);
        }
    }

    auto lease = registry_->Types().AcquireValueType(type, TypeKind::Struct);
    if (!lease) {
        return Result<usize>::Failure(lease.Error());
    }

    // Registry 컨테이너를 담은 struct는 값 경로의 시작 위치가 될 수 없어(PathTarget::Value —
    // NoPathAccess) 기본값·필드 읽기를 할 수 없다 — 묶을 때 거부한다(컨테이너 멤버는 f6).
    if (lease.Value().Struct().ContainsReferenceArray()) {
        return Result<usize>::Failure(ErrorCode::Unsupported);
    }

    // 스키마 필드 순으로 bank별 수를 센 뒤 절대 위치를 준다(Ref는 Scalar 수부터, Buf는 Scalar 수 +
    // Ref 수부터 — VmHostBinding::offset). 생성 스키마는 기반 struct 필드를 앞에 펼쳐 담는다
    // (StructInheritance_SchemaFlattensBaseFields).
    const Span<const FieldSchema> fields = lease.Value().Schema().fields;
    // 태그 멤버는 사전과 저장 멤버 FieldId가 있어야 그림·쓰기를 한다(22.5절 a2-D4).
    for (const FieldSchema& field : fields) {
        const char* why = nullptr;
        if (script_tags::TagValueOf(field.value) == script_tags::TagValueKind::None) {
            continue;
        }

        if (auto prepared = PrepareTagValues(why); !prepared) {
            Log::Error(LogScriptHostStruct, "Engine struct {Type} has a tag member but {Reason}",
                       type, why);
            return Result<usize>::Failure(prepared.Error());
        }

        break;
    }

    StructLayout layout;
    layout.type = type;
    layout.firstMember = static_cast<uint32>(structMembers_.Size());
    uint32 counts[sparks::BytecodeBankCount] = {};
    for (const FieldSchema& field : fields) {
        uint8 bank = 0;
        uint8 slots = 0;
        if (FieldShape(field, bank, slots)) {
            counts[bank] += slots;
        }
    }

    const uint32 total = counts[0] + counts[1] + counts[2];
    if (total == 0) {
        // NEWS는 0 slot 엔진 struct를 계약 위반으로 본다(SparksVm 6.5절) — 묶지 않는다.
        return Result<usize>::Failure(ErrorCode::Unsupported);
    }

    if (total > NumericLimits<uint16>::Max()) {
        return Result<usize>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = structMembers_.TryReserve(structMembers_.Size() + fields.Size());
        !reserved) {
        return Result<usize>::Failure(reserved.Error());
    }

    uint32 next[sparks::BytecodeBankCount] = {0, counts[0], counts[0] + counts[1]};
    for (const FieldSchema& field : fields) {
        StructMember member;
        if (!FieldShape(field, member.bank, member.slots)) {
            continue;
        }

        member.field = field.id;
        member.value = field.value;
        member.element = field.element;
        member.readOnly = HasFlag(field.flags, FieldFlags::ReadOnly);
        member.exposure = field.flags;
        member.offset = static_cast<uint16>(next[member.bank]);
        next[member.bank] += member.slots;
        static_cast<void>(structMembers_.TryPushBack(member)); // 예약했다
        ++layout.memberCount;
    }

    for (uint32 bank = 0; bank < sparks::BytecodeBankCount; ++bank) {
        layout.slots[bank] = static_cast<uint16>(counts[bank]);
    }

    // 모든 스키마 필드가 배치 멤버이고 EditorOnly 멤버가 없어야 완전하다(EditorOnly 멤버는 에디터
    // 데이터 빌드에만 있어 빌드마다 판정이 갈린다 — 게임 빌드에도 남는 editorOnlyFieldIds로 본다,
    // 12절 EI2f8c).
    bool editorOnly = lease.Value().Schema().editorOnlyFieldIds.Size() != 0;
    for (const FieldSchema& field : fields) {
        editorOnly = editorOnly || HasFlag(field.flags, FieldFlags::EditorOnly);
    }

    layout.complete = layout.memberCount == fields.Size() && !editorOnly;
    if (auto pushed = structLayouts_.TryPushBack(layout); !pushed) {
        static_cast<void>(structMembers_.TryRemoveAt(layout.firstMember, layout.memberCount));
        return Result<usize>::Failure(pushed.Error());
    }

    return Result<usize>::Success(structLayouts_.Size() - 1);
}

Result<usize> ScriptHost::AddStructLayout(TypeId type, Span<const StructMember> members,
                                          const uint16 (&slots)[sparks::BytecodeBankCount],
                                          usize& mismatch) noexcept {
    using Out = Result<usize>;
    for (const StructLayout& existing : structLayouts_) {
        if (existing.type == type && !existing.retired && !existing.superseded) {
            return Out::Failure(ErrorCode::AlreadyExists);
        }
    }

    // bank마다 절대 위치의 시작이다(Ref는 Scalar 수부터, Buf는 Scalar 수 + Ref 수부터).
    const uint32 starts[sparks::BytecodeBankCount] = {0, slots[0], uint32(slots[0]) + slots[1]};
    uint32 counts[sparks::BytecodeBankCount] = {};
    for (usize index = 0; index < members.Size(); ++index) {
        const StructMember& member = members[index];
        uint8 bank = 0;
        uint8 count = 0;
        mismatch = index;
        FieldSchema shape;
        shape.value = member.value;
        shape.element = member.element;
        // 상자 멤버(컨테이너·`S?`)는 Buf 1 slot이다(12절 EI2f8e3e2 — 변환은 기록이 한다).
        const bool boxShaped = member.box != nullptr && member.box->fromVm != nullptr &&
                               member.box->toVm != nullptr && member.bank == StructBufBank &&
                               member.slots == 1;
        if (member.box != nullptr && !boxShaped) {
            return Out::Failure(ErrorCode::TypeMismatch);
        }

        // Sparks `Tag` 멤버는 Scalar 1이다(18장 22.5절 a2-D5 — 엔진 struct 규칙 `?<n>`과 다르다).
        const bool plainTagShaped =
            member.plainTag &&
            script_tags::TagValueOf(member.value) == script_tags::TagValueKind::Tag &&
            member.bank == StructScalarBank && member.slots == 1;
        if (member.plainTag && !plainTagShaped) {
            return Out::Failure(ErrorCode::TypeMismatch);
        }

        // Sparks struct의 `Class<T>` 멤버는 Scalar 1, `Class<T>?` 멤버는 Scalar 2다(23장 27.9절
        // g4c1-D3 — bytecode 칸 수를 따른다. 엔진 struct 멤버는 늘 2다).
        const bool classShaped = member.value.kind == ValueKind::ClassReference &&
                                 member.bank == StructScalarBank &&
                                 (member.slots == 1 || member.slots == ScriptOptionalClassSlots);
        // Sparks struct의 `InputAction`·`InputAction?` 멤버(Guid 칸)와 에셋 `T`·`T?` 멤버(소프트
        // 참조 칸 — 25장 29.7절 a2-D2)는 Ref 1 host 값이다(23장 27.15절 g5b-D3 — host 값 종류가
        // 있는 멤버만).
        const bool hostShaped = (member.value.kind == ValueKind::Guid ||
                                 member.value.kind == ValueKind::SoftObjectReference) &&
                                member.hostValue != ScriptHostValueKind::None &&
                                member.bank == StructRefBank && member.slots == 1;
        if (member.value.kind == ValueKind::Guid && !hostShaped) {
            return Out::Failure(ErrorCode::TypeMismatch);
        }

        // Sparks struct의 `Soft<T>` 멤버는 Scalar 2, `Soft<T>?` 멤버는 Scalar 3이다(25장 29.30절
        // c3-D2 — bytecode 칸 수를 따른다. 엔진 struct 멤버는 늘 3이다).
        const bool softShaped =
            member.value.kind == ValueKind::SoftObjectReference &&
            member.hostValue == ScriptHostValueKind::None && member.bank == StructScalarBank &&
            (member.slots == ScriptSoftSlots || member.slots == ScriptOptionalSoftSlots);
        if ((!boxShaped && !plainTagShaped && !classShaped && !hostShaped && !softShaped &&
             (!FieldShape(shape, bank, count) || bank != member.bank || count != member.slots)) ||
            member.offset < starts[member.bank] ||
            uint32(member.offset) + member.slots > starts[member.bank] + slots[member.bank]) {
            return Out::Failure(ErrorCode::TypeMismatch);
        }

        for (usize other = 0; other < index; ++other) {
            const StructMember& before = members[other];
            if (before.offset < uint32(member.offset) + member.slots &&
                member.offset < uint32(before.offset) + before.slots) {
                return Out::Failure(ErrorCode::TypeMismatch);
            }
        }

        counts[member.bank] += member.slots;
    }

    mismatch = members.Size();
    for (uint32 bank = 0; bank < sparks::BytecodeBankCount; ++bank) {
        if (counts[bank] != slots[bank]) {
            return Out::Failure(ErrorCode::TypeMismatch);
        }
    }

    if (auto reserved = structMembers_.TryReserve(structMembers_.Size() + members.Size());
        !reserved) {
        return Out::Failure(reserved.Error());
    }

    StructLayout layout;
    layout.type = type;
    layout.firstMember = static_cast<uint32>(structMembers_.Size());
    layout.memberCount = static_cast<uint32>(members.Size());
    for (uint32 bank = 0; bank < sparks::BytecodeBankCount; ++bank) {
        layout.slots[bank] = slots[bank];
    }

    // 런타임 struct 멤버는 모두 배치 멤버다(XF10a 범위 밖 멤버는 등록이 거부했다).
    layout.complete = true;
    for (const StructMember& member : members) {
        static_cast<void>(structMembers_.TryPushBack(member)); // 예약했다
    }

    if (auto pushed = structLayouts_.TryPushBack(layout); !pushed) {
        static_cast<void>(structMembers_.TryRemoveAt(layout.firstMember, layout.memberCount));
        return Out::Failure(pushed.Error());
    }

    return Out::Success(structLayouts_.Size() - 1);
}

void ScriptHost::RetireStructLayout(TypeId type) noexcept {
    for (usize index = 0; index < structLayouts_.Size(); ++index) {
        if (structLayouts_[index].type == type) {
            RetireStructLayoutAt(index);
        }
    }
}

void ScriptHost::RetireStructLayoutAt(usize index) noexcept {
    // 상자 변환은 해제된 런타임 struct 기록에 있었다 — 끊긴 포인터를 남기지 않는다(배치 번호는
    // 남고 BuildImage·WriteStructMembers가 은퇴 배치를 받으면 Fatal이다).
    StructLayout& layout = structLayouts_[index];
    layout.retired = true;
    for (uint32 at = 0; at < layout.memberCount; ++at) {
        structMembers_[layout.firstMember + at].box = nullptr;
    }
}

void ScriptHost::ReleaseStructImages(TypeId type) noexcept {
    for (usize index = 0; index < structLayouts_.Size(); ++index) {
        if (structLayouts_[index].type == type) {
            ReleaseStructImagesAt(index);
        }
    }
}

void ScriptHost::ReleaseStructImagesAt(usize index) noexcept {
    // 그림 트리의 그림·slot·자식은 배열에 남는다(번호가 가리키지 않는다 — 배치는 해제 뒤 찾지
    // 않는다). 상자만 놓아 struct lease를 돌려준다.
    StructLayout& layout = structLayouts_[index];
    if (layout.defaults == NoImage) {
        return;
    }

    if (usize(layout.firstDefaultBox) + layout.defaultBoxCount > imageBoxes_.Size()) {
        platform::Fatal("Script struct default image boxes lie outside the image box table");
    }

    for (uint32 at = 0; at < layout.defaultBoxCount; ++at) {
        imageBoxes_[layout.firstDefaultBox + at].value.Reset();
        imageBoxes_[layout.firstDefaultBox + at].member = nullptr;
    }

    layout.defaults = NoImage;
    layout.defaultBoxCount = 0;
}

usize ScriptHost::SupersedeStructLayout(TypeId type) noexcept {
    for (usize index = 0; index < structLayouts_.Size(); ++index) {
        StructLayout& layout = structLayouts_[index];
        if (layout.type == type && !layout.retired && !layout.superseded) {
            layout.superseded = true;
            return index;
        }
    }

    return NoStructLayout;
}

void ScriptHost::RestoreStructLayout(TypeId type, usize superseded) noexcept {
    for (usize index = 0; index < structLayouts_.Size(); ++index) {
        const StructLayout& layout = structLayouts_[index];
        if (layout.type == type && !layout.retired && !layout.superseded) {
            ReleaseStructImagesAt(index);
            RetireStructLayoutAt(index);
        }
    }

    if (superseded != NoStructLayout) {
        structLayouts_[superseded].superseded = false;
    }
}

const ScriptHost::StructMember* ScriptHost::FindStructMember(usize layout,
                                                             Guid field) const noexcept {
    const StructLayout& entry = structLayouts_[layout];
    for (uint32 index = 0; index < entry.memberCount; ++index) {
        const StructMember& member = structMembers_[entry.firstMember + index];
        if (member.field == field) {
            return &member;
        }
    }

    return nullptr;
}

Result<uint32> ScriptHost::BuildImage(const PathTarget& target, PathStep* steps, usize depth,
                                      usize layout) noexcept {
    using Out = Result<uint32>;
    if (structLayouts_[layout].retired) {
        platform::Fatal("Script struct image built from a retired layout");
    }

    if (depth + 1 + script_math::MaxLeafDepth > MaxPropertyPathSteps) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    // 그림 자리를 먼저 잡는다(배열은 늘어나며 옮겨질 수 있으므로 아래는 번호로만 쓴다).
    const uint32 scalarRefSlots =
        uint32(structLayouts_[layout].slots[0]) + structLayouts_[layout].slots[1];
    const uint32 childCount = structLayouts_[layout].slots[2];
    StructImage image;
    image.layout = static_cast<uint32>(layout);
    image.firstSlot = static_cast<uint32>(imageSlots_.Size());
    image.firstChild = static_cast<uint32>(imageChildren_.Size());
    if (auto slots = imageSlots_.TryResize(imageSlots_.Size() + scalarRefSlots); !slots) {
        return Out::Failure(slots.Error());
    }

    if (auto children = imageChildren_.TryResize(imageChildren_.Size() + childCount); !children) {
        return Out::Failure(children.Error());
    }

    if (auto pushed = images_.TryPushBack(image); !pushed) {
        return Out::Failure(pushed.Error());
    }

    const uint32 index = static_cast<uint32>(images_.Size() - 1);
    const uint32 memberCount = structLayouts_[layout].memberCount;
    for (uint32 at = 0; at < memberCount; ++at) {
        const StructMember member = structMembers_[structLayouts_[layout].firstMember + at];
        steps[depth] = PathStep{member.field};
        const PropertyPath memberPath{Span<const PathStep>(steps, depth + 1)};
        if (member.bank == StructBufBank) {
            const uint32 child = member.offset - scalarRefSlots;
            if (member.box != nullptr) {
                // 상자 멤버: 멤버를 상자로 분리해 둔다(VM 버퍼는 MaterializeChild가 만든다).
                auto made = UniquePtr<DetachedValue>::TryMake(*allocator_, *allocator_);
                if (!made) {
                    return Out::Failure(made.Error());
                }

                if (auto detached =
                        PathDetach(*registry_, access_, target, memberPath, *made.Value());
                    !detached) {
                    return Out::Failure(detached.Error());
                }

                ImageBox entry;
                entry.value = Move(made.Value());
                entry.member = member.box;
                if (auto pushed = imageBoxes_.TryPushBack(Move(entry)); !pushed) {
                    return Out::Failure(pushed.Error());
                }

                imageChildren_[image.firstChild + child] =
                    ImageChild{ImageChildKind::Box, uint32(imageBoxes_.Size() - 1)};
                continue;
            }

            if (script_tags::TagValueOf(member.value) == script_tags::TagValueKind::TagSet) {
                // TagSet 멤버: 번호를 [수, 번호…]로 imageSlots_ 끝에 둔다(VM 버퍼는
                // MaterializeChild가 만든다 — 이 그림의 slot 구역은 이미 잡았다).
                if (auto prepared = EnsureTagValues(); !prepared) {
                    return Out::Failure(prepared.Error());
                }

                Array<Guid> ids(*allocator_);
                if (auto read = ReadTagSetAt(target, steps, depth + 1, ids); !read) {
                    return Out::Failure(read.Error());
                }

                char label[script_tags::MemberLabelBytes];
                Array<uint64> numbers(*allocator_);
                if (auto made = TagNumbersOf(
                        ids.View(), script_tags::MemberLabel(member.field, Span<char>(label)),
                        numbers);
                    !made) {
                    return Out::Failure(made.Error());
                }

                const uint32 start = static_cast<uint32>(imageSlots_.Size());
                if (auto grown = imageSlots_.TryResize(imageSlots_.Size() + 1 + numbers.Size());
                    !grown) {
                    return Out::Failure(grown.Error());
                }

                imageSlots_[start] = numbers.Size();
                for (usize at = 0; at < numbers.Size(); ++at) {
                    imageSlots_[start + 1 + at] = numbers[at];
                }

                imageChildren_[image.firstChild + child] =
                    ImageChild{ImageChildKind::TagSet, start};
                continue;
            }

            if (member.value.kind == ValueKind::Text) {
                // 보일 글자 없는 Text는 null 자식이다(19장 b-D5).
                FieldValue value(*allocator_);
                if (auto read = PathRead(*registry_, access_, target, memberPath, value); !read) {
                    return Out::Failure(read.Error());
                }

                if (!value.text.IsValid() || value.text.IsEmpty()) {
                    continue;
                }

                if (auto pushed = imageTexts_.TryPushBack(Move(value.text)); !pushed) {
                    return Out::Failure(pushed.Error());
                }

                imageChildren_[image.firstChild + child] =
                    ImageChild{ImageChildKind::Text, uint32(imageTexts_.Size() - 1)};
                continue;
            }

            if (member.value.kind == ValueKind::Utf8String ||
                member.value.kind == ValueKind::Optional) {
                FieldValue value(*allocator_);
                if (auto read = PathRead(*registry_, access_, target, memberPath, value); !read) {
                    return Out::Failure(read.Error());
                }

                // Optional<String> 멤버의 없음은 null 자식이다(12절 EI2f5e2).
                if (member.value.kind == ValueKind::Optional && !value.present) {
                    continue;
                }

                if (auto pushed = imageStrings_.TryPushBack(Move(value.string)); !pushed) {
                    return Out::Failure(pushed.Error());
                }

                imageChildren_[image.firstChild + child] =
                    ImageChild{ImageChildKind::String, uint32(imageStrings_.Size() - 1)};
                continue;
            }

            auto nested = StructLayoutIndex(member.value.type);
            if (!nested) {
                return Out::Failure(nested.Error());
            }

            auto built = BuildImage(target, steps, depth + 1, nested.Value());
            if (!built) {
                return built;
            }

            imageChildren_[image.firstChild + child] =
                ImageChild{ImageChildKind::Struct, built.Value()};
            continue;
        }

        uint64* slots = imageSlots_.Data() + image.firstSlot + member.offset;
        if (script_tags::TagValueOf(member.value) == script_tags::TagValueKind::Tag) {
            // Tag 멤버: `?<n>`(빈·모르는 저장 id는 없음 — 모르는 id는 Warning, 22.5절 a2-D3).
            // Sparks `Tag` 멤버(Scalar 1)는 없음이 없다 — 빈·모르는 id는 그 값의 거부다.
            if (auto prepared = EnsureTagValues(); !prepared) {
                return Out::Failure(prepared.Error());
            }

            auto id = ReadTagAt(target, steps, depth + 1);
            if (!id) {
                return Out::Failure(id.Error());
            }

            char label[script_tags::MemberLabelBytes];
            const StringView name = script_tags::MemberLabel(member.field, Span<char>(label));
            if (member.plainTag) {
                const uint64 number = TagNumberOf(id.Value());
                if (number == 0) {
                    Log::Error(LogScriptHostStruct,
                               "Engine value for script {Member} holds the empty or unknown tag "
                               "id {Id}; a Sparks Tag member cannot hold none",
                               name, id.Value());
                    return Out::Failure(ErrorCode::InvalidArgument);
                }

                imageSlots_[image.firstSlot + member.offset] = number;
                continue;
            }

            TagSlotsOf(id.Value(), name, imageSlots_.Data() + image.firstSlot + member.offset);
            continue;
        }

        const script_math::MathMirror* mirror = member.value.kind == ValueKind::Struct
                                                    ? script_math::FindMathMirror(member.value.type)
                                                    : nullptr;
        if (mirror != nullptr) {
            // 수학 미러 멤버: "멤버 접두 + 미러 잎" 경로(12절 EI2f5 — EI2f4 잎 일반화).
            double values[script_math::MaxMathSlots] = {};
            if (auto read = ReadMathAt(target, steps, depth, *mirror, values); !read) {
                return Out::Failure(read.Error());
            }

            if (!script_math::SlotsFromValues(*mirror, values, slots)) {
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            continue;
        }

        // 수학 Optional 멤버: [있음, 성분] — unset이면 모든 slot 0(23장 27.3절 g1-D3).
        if (const script_math::MathMirror* inner = OptionalMathMirror(member.value, member.element);
            inner != nullptr) {
            auto set = PathIsOptionalSet(*registry_, access_, target, memberPath);
            if (!set) {
                return Out::Failure(set.Error());
            }

            if (!set.Value()) {
                continue;
            }

            double values[script_math::MaxMathSlots] = {};
            if (auto read = ReadMathAt(target, steps, depth, *inner, values); !read) {
                return Out::Failure(read.Error());
            }

            if (!script_math::SlotsFromValues(*inner, values, slots + 1)) {
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            slots[0] = 1;
            continue;
        }

        FieldValue value(*allocator_);
        if (auto read = PathRead(*registry_, access_, target, memberPath, value); !read) {
            return Out::Failure(read.Error());
        }

        // 단일 값 Optional 멤버: [있음, 내부 slot] — 없음은 모든 slot 0(12절 EI2f5e2).
        if (member.value.kind == ValueKind::Optional) {
            if (!value.present) {
                continue;
            }

            uint64 inner[MaxValueSlots] = {};
            if (!ScalarsOf(member.element, value, inner)) {
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            slots[0] = 1;
            for (uint32 slot = 1; slot < member.slots; ++slot) {
                slots[slot] = inner[slot - 1];
            }

            continue;
        }

        // 엔진 id → host 값(23장 27.15절 g5b-D3 — 사전 밖 id는 원인 로그 뒤 거부).
        if (member.hostValue != ScriptHostValueKind::None) {
            // 에셋 멤버는 경로 없는 소프트 참조만 받는다(에셋 단위 — 12절 EI2f3).
            if (member.value.kind == ValueKind::SoftObjectReference &&
                value.string.ByteCount() != 0) {
                Log::Error(LogScriptHostStruct,
                           "An engine soft reference with an object path ('{Path}') cannot be "
                           "read as a Sparks asset value",
                           value.string.View());
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            auto made = HostValueOfId(member.hostValue, value.guid, HostValueMemberLabel,
                                      member.value.type, member.hostValueRequired);
            if (!made) {
                return Out::Failure(made.Error());
            }

            slots[0] = made.Value();
            continue;
        }

        if (member.bank == StructRefBank) {
            auto encoded = ToVm(value.reference);
            if (!encoded) {
                return Out::Failure(encoded.Error());
            }

            slots[0] = encoded.Value();
            continue;
        }

        // Soft 멤버는 멤버 slot 수로 바꾼다(Sparks `Soft<T>` 2·`Soft<T>?`와 엔진 struct 3 — 25장
        // 29.30절 c3-D2). 경로 있는 참조는 Sparks 값이 될 수 없다(에셋 단위 — 12절 EI2f3).
        if (member.value.kind == ValueKind::SoftObjectReference) {
            if (value.string.ByteCount() != 0) {
                Log::Error(LogScriptHostStruct,
                           "An engine soft reference with an object path ('{Path}') cannot be "
                           "read as a Sparks Soft value",
                           value.string.View());
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            if (auto made = SoftSlotsOf(value.guid, member.slots, StructMemberLabel, slots);
                !made) {
                return Out::Failure(made.Error());
            }

            continue;
        }

        // ClassRef 멤버는 멤버 slot 수로 바꾼다(Sparks `Class<T>` 1·`Class<T>?`와 엔진 struct 2 —
        // 23장 27.9절 g4c1-D3).
        if (member.value.kind == ValueKind::ClassReference) {
            if (auto numbered = ClassSlotsOf(value.guid, member.slots, slots); !numbered) {
                return Out::Failure(numbered.Error());
            }

            continue;
        }

        if (member.value.kind == ValueKind::Name) {
            SlotsFromName(value.name, slots);
            continue;
        }

        uint64 scalar[MaxValueSlots] = {};
        if (!ScalarsOf(member.value, value, scalar)) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        for (uint32 slot = 0; slot < member.slots; ++slot) {
            slots[slot] = scalar[slot];
        }
    }

    return Out::Success(index);
}

Result<sparks::VmBuffer*> ScriptHost::MaterializeChild(sparks::VmExecution& execution, uint32 image,
                                                       uint32 index) noexcept {
    const ImageChild child = imageChildren_[images_[image].firstChild + index];
    switch (child.kind) {
    case ImageChildKind::String:
        return execution.NewString(imageStrings_[child.index].View());
    case ImageChildKind::Text:
        return TextBufferOf(execution, imageTexts_[child.index]);
    case ImageChildKind::Struct:
        return MaterializeImage(execution, child.index);
    case ImageChildKind::Box: {
        const ImageBox& entry = imageBoxes_[child.index];
        sparks::VmBuffer* made = nullptr;
        if (auto converted = entry.member->toVm(entry.member->context, entry.value->Value(), made);
            !converted) {
            return Result<sparks::VmBuffer*>::Failure(converted.Error());
        }

        return Result<sparks::VmBuffer*>::Success(made);
    }
    case ImageChildKind::TagSet: {
        // 빈 집합은 null이다(TagSetOf와 같다).
        const usize count = static_cast<usize>(imageSlots_[child.index]);
        if (count == 0) {
            return Result<sparks::VmBuffer*>::Success(nullptr);
        }

        return execution.NewTagSet(Span<const uint64>(imageSlots_.Data() + child.index + 1, count));
    }
    default:
        return Result<sparks::VmBuffer*>::Success(nullptr);
    }
}

Result<sparks::VmBuffer*> ScriptHost::MaterializeImage(sparks::VmExecution& execution,
                                                       uint32 image) noexcept {
    using Out = Result<sparks::VmBuffer*>;
    const StructImage entry = images_[image];
    const StructLayout& layout = structLayouts_[entry.layout];
    const uint32 scalars = layout.slots[0];
    const uint32 refs = layout.slots[1];
    const uint32 childCount = layout.slots[2];
    Array<sparks::VmBuffer*> children(*allocator_);
    if (auto reserved = children.TryReserve(childCount); !reserved) {
        return Out::Failure(reserved.Error());
    }

    for (uint32 index = 0; index < childCount; ++index) {
        auto child = MaterializeChild(execution, image, index);
        if (!child) {
            // 아직 부모에 넣지 않은 자식을 놓는다(부모는 만들지 않는다).
            for (sparks::VmBuffer* made : children) {
                execution.Release(made);
            }

            return child;
        }

        static_cast<void>(children.TryPushBack(child.Value())); // 예약했다
    }

    // NewStruct는 실패해도 자식을 넘겨받는다.
    const uint64* slots = imageSlots_.Data() + entry.firstSlot;
    return execution.NewStruct(Span<const uint64>(slots, scalars),
                               Span<const uint64>(slots + scalars, refs), children.View());
}

void ScriptHost::TruncateImages(const usize (&sizes)[ImageArrays]) noexcept {
    // 끝 구간 제거는 실패하지 않는다(범위 안 — capacity 유지).
    if (images_.Size() > sizes[0]) {
        static_cast<void>(images_.TryRemoveAt(sizes[0], images_.Size() - sizes[0]));
    }

    if (imageSlots_.Size() > sizes[1]) {
        static_cast<void>(imageSlots_.TryRemoveAt(sizes[1], imageSlots_.Size() - sizes[1]));
    }

    if (imageChildren_.Size() > sizes[2]) {
        static_cast<void>(imageChildren_.TryRemoveAt(sizes[2], imageChildren_.Size() - sizes[2]));
    }

    if (imageStrings_.Size() > sizes[3]) {
        static_cast<void>(imageStrings_.TryRemoveAt(sizes[3], imageStrings_.Size() - sizes[3]));
    }

    // 상자를 놓으면 그 lease도 돌아간다.
    if (imageBoxes_.Size() > sizes[4]) {
        static_cast<void>(imageBoxes_.TryRemoveAt(sizes[4], imageBoxes_.Size() - sizes[4]));
    }

    if (imageTexts_.Size() > sizes[5]) {
        static_cast<void>(imageTexts_.TryRemoveAt(sizes[5], imageTexts_.Size() - sizes[5]));
    }
}

Result<uint32> ScriptHost::DefaultImage(usize layout) noexcept {
    // schema 기본값 그림은 struct 타입마다 한 번 만든다(기본 생성한 값에서 멤버를 읽는다).
    if (structLayouts_[layout].defaults != NoImage) {
        return Result<uint32>::Success(structLayouts_[layout].defaults);
    }

    // 대체된 배치(29장 32.15절 b4b-D5)는 지금 revision의 값으로 그림을 만들 수 없다(모양이 다르다).
    if (structLayouts_[layout].superseded) {
        return Result<uint32>::Failure(ErrorCode::StaleHandle);
    }

    auto lease = registry_->Types().AcquireValueType(structLayouts_[layout].type, TypeKind::Struct);
    if (!lease) {
        return Result<uint32>::Failure(lease.Error());
    }

    const RuntimeStructOps& ops = lease.Value().StructOps();
    auto storage = allocator_->Allocate(ops.size, ops.alignment);
    if (!storage) {
        return Result<uint32>::Failure(storage.Error());
    }

    if (auto made = ::rocks::detail::ConstructValue(ops, storage.Value(), *allocator_); !made) {
        static_cast<void>(allocator_->Deallocate(storage.Value()));
        return Result<uint32>::Failure(made.Error());
    }

    const usize sizes[] = {images_.Size(),       imageSlots_.Size(), imageChildren_.Size(),
                           imageStrings_.Size(), imageBoxes_.Size(), imageTexts_.Size()};
    PathStep steps[MaxPropertyPathSteps];
    auto built = BuildImage(
        PathTarget::Value(lease.Value(), lease.Value().Struct(), storage.Value(), *allocator_),
        steps, 0, layout);
    ops.destroy(storage.Value());
    static_cast<void>(allocator_->Deallocate(storage.Value()));
    if (!built) {
        TruncateImages(sizes);
        return built;
    }

    structLayouts_[layout].defaults = built.Value();
    structLayouts_[layout].firstDefaultBox = static_cast<uint32>(sizes[4]);
    structLayouts_[layout].defaultBoxCount = static_cast<uint32>(imageBoxes_.Size() - sizes[4]);
    return built;
}

sparks::VmFaultKind ScriptHost::SetStructArgument(sparks::VmHostCall& call, const Binding& binding,
                                                  FunctionCall& invocation, usize index,
                                                  const sparks::VmBuffer* value) noexcept {
    const ValueType& type = invocation.Function().Schema().parameters[index].value;
    auto layout = StructLayoutIndex(type.type);
    if (!layout) {
        return Fault(call, binding, "lay out a struct argument", layout.Error());
    }

    if (!StructShapeMatches(value, layout.Value())) {
        return Fault(call, binding, "convert a script struct value", ErrorCode::TypeMismatch);
    }

    auto lease = registry_->Types().AcquireValueType(type.type, TypeKind::Struct);
    if (!lease) {
        return Fault(call, binding, "acquire a struct argument type", lease.Error());
    }

    void* slot = invocation.StructArgument(index, lease.Value());
    if (slot == nullptr) {
        return Fault(call, binding, "set an argument", ErrorCode::TypeMismatch);
    }

    // 칸은 Prepare가 기본값으로 만들어 두었다 — 대응 멤버만 쓴다(숨은 멤버는 기본값, 12절).
    PathStep steps[MaxPropertyPathSteps];
    if (auto written = WriteStructMembers(
            PathTarget::Value(lease.Value(), lease.Value().Struct(), slot, *allocator_), steps, 0,
            layout.Value(), *value);
        !written) {
        return Fault(call, binding, "set an argument", written.Error());
    }

    return sparks::VmFaultKind::None;
}

Result<sparks::VmBuffer*> ScriptHost::StructResultBuffer(sparks::VmHostCall& call,
                                                         const Binding& binding,
                                                         const FunctionCall& invocation) noexcept {
    using Out = Result<sparks::VmBuffer*>;
    const ValueType& type = invocation.Function().Schema().result.value;
    auto layout = StructLayoutIndex(type.type);
    auto lease = registry_->Types().AcquireValueType(type.type, TypeKind::Struct);
    const void* slot = lease ? invocation.StructResult(lease.Value()) : nullptr;
    if (!layout || slot == nullptr) {
        static_cast<void>(Fault(call, binding, "read the result", ErrorCode::TypeMismatch));
        return Out::Failure(ErrorCode::TypeMismatch);
    }

    return StructBufferAt(call, binding, lease.Value(), slot, layout.Value());
}

sparks::VmFaultKind ScriptHost::WriteOptionalStructResult(sparks::VmHostCall& call,
                                                          const Binding& binding,
                                                          const FunctionCall& invocation) noexcept {
    const ValueType& type = invocation.Function().Schema().result.element;
    auto layout = StructLayoutIndex(type.type);
    auto lease = registry_->Types().AcquireValueType(type.type, TypeKind::Struct);
    const void* slot = nullptr;
    if (!layout || !lease || !invocation.OptionalStructResult(lease.Value(), slot)) {
        return Fault(call, binding, "read the result", ErrorCode::TypeMismatch);
    }

    sparks::VmBuffer* buffer = nullptr;
    if (slot != nullptr) {
        auto made = StructBufferAt(call, binding, lease.Value(), slot, layout.Value());
        if (!made) {
            return sparks::VmFaultKind::ContractViolation; // 원인은 StructBufferAt이 남겼다
        }

        if (made.Value() == nullptr) {
            return sparks::VmFaultKind::None; // 할당 실패를 알렸다
        }

        buffer = made.Value();
    }

    return call.PutBuffer(0, buffer) ? sparks::VmFaultKind::None
                                     : sparks::VmFaultKind::ContractViolation;
}

Result<sparks::VmBuffer*> ScriptHost::StructBufferAt(sparks::VmHostCall& call,
                                                     const Binding& binding, const TypeLease& lease,
                                                     const void* slot, usize layout) noexcept {
    using Out = Result<sparks::VmBuffer*>;
    // 결과 칸은 읽기만 한다(경로 읽기 — PathTarget::Value는 쓰기 가능한 주소를 받는다).
    const usize sizes[] = {images_.Size(),       imageSlots_.Size(), imageChildren_.Size(),
                           imageStrings_.Size(), imageBoxes_.Size(), imageTexts_.Size()};
    PathStep steps[MaxPropertyPathSteps];
    auto image =
        BuildImage(PathTarget::Value(lease, lease.Struct(), const_cast<void*>(slot), *allocator_),
                   steps, 0, layout);
    if (!image) {
        TruncateImages(sizes);
        static_cast<void>(Fault(call, binding, "read the result", image.Error()));
        return Out::Failure(image.Error());
    }

    auto made = MaterializeImage(call.Execution(), image.Value());
    TruncateImages(sizes);
    if (!made) {
        call.Fail(made.Error());
        return Out::Success(nullptr);
    }

    return made;
}

sparks::VmFaultKind ScriptHost::InitializeStruct(sparks::VmHostCall& call) noexcept {
    if (call.Binding() >= bindings_.Size() ||
        bindings_[call.Binding()].kind != sparks::BytecodeRefKind::Type) {
        return sparks::VmFaultKind::ContractViolation;
    }

    const Binding& binding = bindings_[call.Binding()];
    auto layout = StructLayoutIndex(binding.owner);
    if (!layout) {
        return Fault(call, binding, "lay out the engine struct", layout.Error());
    }

    auto defaults = DefaultImage(layout.Value());
    if (!defaults) {
        return Fault(call, binding, "read the default value", defaults.Error());
    }

    const StructLayout& entry = structLayouts_[layout.Value()];
    const StructImage image = images_[defaults.Value()];
    if (call.Scalars().Size() != entry.slots[0] || call.Refs().Size() != entry.slots[1] ||
        call.StructBuffer() == nullptr) {
        return Fault(call, binding, "fill the new struct", ErrorCode::InvalidArgument);
    }

    for (uint32 slot = 0; slot < entry.slots[0]; ++slot) {
        call.Scalars()[slot] = imageSlots_[image.firstSlot + slot];
    }

    for (uint32 slot = 0; slot < entry.slots[1]; ++slot) {
        call.Refs()[slot] = imageSlots_[image.firstSlot + entry.slots[0] + slot];
    }

    for (uint32 index = 0; index < entry.slots[2]; ++index) {
        auto child = MaterializeChild(call.Execution(), defaults.Value(), index);
        if (!child) {
            return Fault(call, binding, "make a default member", child.Error());
        }

        if (!call.Execution().SetStructChild(call.StructBuffer(), index, child.Value())) {
            return Fault(call, binding, "fill the new struct", ErrorCode::InvalidArgument);
        }
    }

    return sparks::VmFaultKind::None;
}

bool ScriptHost::StructShapeMatches(const sparks::VmBuffer* value, usize layout) noexcept {
    // VM은 FieldFits로 스스로를 지키지만 host의 구역 읽기에는 이 대조가 없다(12절 EI2f5).
    if (value == nullptr || value->kind != sparks::VmBufferKind::Struct) {
        return false;
    }

    const uint32 scalars = structLayouts_[layout].slots[0];
    const uint32 refs = structLayouts_[layout].slots[1];
    if (value->indexCapacity != scalars || value->capacity != structLayouts_[layout].slots[2] ||
        uint64(value->count) != uint64(scalars) + refs + value->capacity) {
        return false;
    }

    const uint32 memberCount = structLayouts_[layout].memberCount;
    for (uint32 at = 0; at < memberCount; ++at) {
        const StructMember member = structMembers_[structLayouts_[layout].firstMember + at];
        if (member.bank != StructBufBank) {
            continue;
        }

        const sparks::VmBuffer* child =
            sparks::VmStructChildAt(value, member.offset - scalars - refs);
        // 상자 멤버의 모양은 변환(fromVm)이 본다 — null은 빈 컨테이너·없음이다.
        if (member.box != nullptr) {
            continue;
        }

        // TagSet 멤버의 null은 빈 집합이다(번호는 쓰기가 본다).
        if (script_tags::TagValueOf(member.value) == script_tags::TagValueKind::TagSet) {
            if (child != nullptr && child->kind != sparks::VmBufferKind::TagSet) {
                return false;
            }

            continue;
        }

        // Text의 null은 빈 Text다.
        if (member.value.kind == ValueKind::Text) {
            if (child != nullptr && child->kind != sparks::VmBufferKind::Text) {
                return false;
            }

            continue;
        }

        if (member.value.kind == ValueKind::Utf8String ||
            member.value.kind == ValueKind::Optional) {
            // 문자열의 null은 빈 글자, Optional<String>의 null은 없음이다.
            if (child != nullptr && child->kind != sparks::VmBufferKind::String) {
                return false;
            }

            continue;
        }

        auto nested = StructLayoutIndex(member.value.type);
        if (!nested || !StructShapeMatches(child, nested.Value())) {
            return false;
        }
    }

    return true;
}

bool ScriptHost::LayoutCoversAllMembers(usize layout) noexcept {
    if (layout >= structLayouts_.Size() || !structLayouts_[layout].complete) {
        return false;
    }

    // 중첩 엔진 struct 멤버도 모두 대응해야 한다(배치는 번호로 다시 찾는다 — 재귀가 배치를 늘릴
    // 수 있다).
    const uint32 first = structLayouts_[layout].firstMember;
    const uint32 count = structLayouts_[layout].memberCount;
    for (uint32 at = 0; at < count; ++at) {
        const ValueType value = structMembers_[first + at].value;
        if (value.kind != ValueKind::Struct || script_math::FindMathMirror(value.type) != nullptr ||
            script_tags::TagValueOf(value) != script_tags::TagValueKind::None) {
            continue;
        }

        auto nested = StructLayoutIndex(value.type);
        if (!nested || !LayoutCoversAllMembers(nested.Value())) {
            return false;
        }
    }

    return true;
}

Result<sparks::VmBuffer*> ScriptHost::StructValueToVm(sparks::VmExecution& execution, TypeId type,
                                                      const void* value) noexcept {
    auto layout = StructLayoutIndex(type);
    if (!layout) {
        return Result<sparks::VmBuffer*>::Failure(layout.Error());
    }

    auto lease = registry_->Types().AcquireValueType(type, TypeKind::Struct);
    if (!lease) {
        return Result<sparks::VmBuffer*>::Failure(ErrorCode::NotFound);
    }

    // 경로 대상은 쓰기 가능한 칸을 받지만 이 길은 읽기만 한다(image 만들기).
    return StructBufferOf(execution,
                          PathTarget::Value(lease.Value(), lease.Value().Struct(),
                                            const_cast<void*>(value), *allocator_),
                          layout.Value());
}

Result<sparks::VmBuffer*> ScriptHost::StructBufferOf(sparks::VmExecution& execution,
                                                     const PathTarget& target,
                                                     usize layout) noexcept {
    const usize sizes[] = {images_.Size(),       imageSlots_.Size(), imageChildren_.Size(),
                           imageStrings_.Size(), imageBoxes_.Size(), imageTexts_.Size()};
    PathStep steps[MaxPropertyPathSteps];
    auto image = BuildImage(target, steps, 0, layout);
    if (!image) {
        TruncateImages(sizes);
        return Result<sparks::VmBuffer*>::Failure(image.Error());
    }

    auto made = MaterializeImage(execution, image.Value());
    TruncateImages(sizes);
    return made;
}

Result<void> ScriptHost::WriteStructValue(const PathTarget& target, usize layout,
                                          const sparks::VmBuffer& value) noexcept {
    if (!StructShapeMatches(&value, layout)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return WriteStructNested(target, layout, value, false);
}

Result<void> ScriptHost::WriteStructNested(const PathTarget& target, usize layout,
                                           const sparks::VmBuffer& value, bool defaults) noexcept {
    // 상자 원소의 struct 값은 새 쓰기로 들어온다 — 자기 참조 struct의 VM 값은 깊이 제한이 없으므로
    // 엔진 깊이 한도(MaxStructDepth) 밖의 중첩은 쓰기 전에 거부한다(Core 붙이기가 정확한 깊이를
    // 막는다 — 이것은 C 스택 방어다).
    if (writeNesting_ > MaxStructDepth) {
        Log::Error(LogScriptHostStruct,
                   "Script struct value nests deeper than the engine struct depth limit {Limit}",
                   MaxStructDepth);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    PathStep steps[MaxPropertyPathSteps];
    ++writeNesting_;
    auto written = WriteStructMembers(target, steps, 0, layout, value, defaults);
    --writeNesting_;
    return written;
}

Result<void> ScriptHost::WriteStructDefaults(const PathTarget& target, usize layout,
                                             const sparks::VmBuffer& value) noexcept {
    if (!StructShapeMatches(&value, layout)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return WriteStructNested(target, layout, value, true);
}

namespace {

// struct 타입의 임시 기본 값이다(상자 멤버 분리 원본 — 12절 EI2f8e3e2). 처음 쓸 때 만들고 소멸 때
// 놓는다(타입 lease를 쥔다).
class DefaultStructSource {
public:
    explicit DefaultStructSource(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    DefaultStructSource(const DefaultStructSource&) = delete;
    DefaultStructSource& operator=(const DefaultStructSource&) = delete;

    ~DefaultStructSource() {
        if (storage_ != nullptr) {
            lease_.StructOps().destroy(storage_);
            static_cast<void>(allocator_->Deallocate(storage_));
        }
    }

    Result<PathTarget> Get(TypeRegistry& types, TypeId type) noexcept {
        if (storage_ == nullptr) {
            auto lease = types.AcquireValueType(type, TypeKind::Struct);
            if (!lease) {
                return Result<PathTarget>::Failure(lease.Error());
            }

            const RuntimeStructOps& ops = lease.Value().StructOps();
            auto storage = allocator_->Allocate(ops.size, ops.alignment);
            if (!storage) {
                return Result<PathTarget>::Failure(storage.Error());
            }

            if (auto made = ::rocks::detail::ConstructValue(ops, storage.Value(), *allocator_);
                !made) {
                static_cast<void>(allocator_->Deallocate(storage.Value()));
                return Result<PathTarget>::Failure(made.Error());
            }

            lease_ = Move(lease.Value());
            storage_ = storage.Value();
        }

        return Result<PathTarget>::Success(
            PathTarget::Value(lease_, lease_.Struct(), storage_, *allocator_));
    }

private:
    Allocator* allocator_;
    TypeLease lease_;
    void* storage_ = nullptr;
};

} // namespace

Result<void> ScriptHost::EnsureTagValues() noexcept {
    // Sparks struct 배치는 사전 없이도 만든다(등록이 World 묶기보다 앞설 수 있다) — 태그 멤버 값을
    // 옮길 때 본다.
    const char* why = nullptr;
    if (auto prepared = PrepareTagValues(why); !prepared) {
        Log::Error(LogScriptHostStruct, "Script struct tag member value cannot move: {Reason}",
                   StringView(why));
        return prepared;
    }

    return Result<void>::Success();
}

Result<void> ScriptHost::WriteStructMembers(const PathTarget& target, PathStep* steps, usize depth,
                                            usize layout, const sparks::VmBuffer& value,
                                            bool defaults) noexcept {
    // 모양은 호출자가 대조했다(StructShapeMatches). VM이 만들 수 없는 값(없는 enum case·float 범위
    // 밖 등)은 TypeMismatch로 돌려 계약 위반이 되게 한다(B33 값 거부의 InvalidArgument와 가른다).
    if (structLayouts_[layout].retired) {
        platform::Fatal("Script struct value written through a retired layout");
    }

    if (depth + 1 + script_math::MaxLeafDepth > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 상자 멤버 분리 원본(처음 상자 멤버에서 만든다).
    DefaultStructSource source(*allocator_);
    const uint32 scalars = structLayouts_[layout].slots[0];
    const uint32 refs = structLayouts_[layout].slots[1];
    const uint32 memberCount = structLayouts_[layout].memberCount;
    for (uint32 at = 0; at < memberCount; ++at) {
        const StructMember member = structMembers_[structLayouts_[layout].firstMember + at];
        // ReadOnly 멤버는 스크립트가 바꿀 수 없다 — 숨은 멤버처럼 엔진 값을 둔다(12절 EI2f5f).
        // 저장된 값의 복원(ReadOnly를 허용한 대상 — 스크립트 struct 필드 load, 12절 EI2f8c)은 쓴다.
        if (member.readOnly && !target.AcceptsReadOnlyWrites()) {
            continue;
        }

        steps[depth] = PathStep{member.field};
        const PropertyPath memberPath{Span<const PathStep>(steps, depth + 1)};
        if (member.bank == StructBufBank) {
            const sparks::VmBuffer* child =
                sparks::VmStructChildAt(&value, member.offset - scalars - refs);
            if (member.box != nullptr) {
                auto from = source.Get(registry_->Types(), structLayouts_[layout].type);
                if (!from) {
                    return Result<void>::Failure(from.Error());
                }

                if (auto written =
                        WriteBoxedMember(target, memberPath, from.Value(), member, child);
                    !written) {
                    return written;
                }

                continue;
            }

            if (script_tags::TagValueOf(member.value) == script_tags::TagValueKind::TagSet) {
                if (auto prepared = EnsureTagValues(); !prepared) {
                    return prepared;
                }

                char label[script_tags::MemberLabelBytes];
                Array<Guid> ids(*allocator_);
                if (auto converted = GuidsOfTagSet(
                        child, script_tags::MemberLabel(member.field, Span<char>(label)), ids);
                    !converted) {
                    // 사전 밖 번호·버퍼 종류는 VM이 만들 수 없는 값이다(계약 위반).
                    return Result<void>::Failure(converted.Error() == ErrorCode::InvalidArgument
                                                     ? ErrorCode::TypeMismatch
                                                     : converted.Error());
                }

                if (auto written = WriteTagSetAt(target, steps, depth + 1, ids.View()); !written) {
                    return written;
                }

                continue;
            }

            if (member.value.kind == ValueKind::Text) {
                // null은 빈 Text다. 다른 종류 버퍼는 모양 대조가 막았다.
                const Text* held = nullptr;
                if (!TextOfBuffer(child, held)) {
                    return Result<void>::Failure(ErrorCode::TypeMismatch);
                }

                FieldValue text(*allocator_);
                text.kind = ValueKind::Text;
                text.text = held != nullptr ? held->Clone() : Text();
                if (auto written = PathWrite(*registry_, access_, target, memberPath, text);
                    !written) {
                    return written;
                }

                continue;
            }

            if (member.value.kind == ValueKind::Utf8String ||
                member.value.kind == ValueKind::Optional) {
                FieldValue text(*allocator_);
                text.kind = ValueKind::Utf8String;
                // Optional<String> 멤버는 null 자식이 없음이다(12절 EI2f5e2).
                text.present = member.value.kind != ValueKind::Optional || child != nullptr;
                if (auto assigned = text.string.TryAssign(sparks::VmStringOf(child)); !assigned) {
                    return assigned;
                }

                if (auto written = PathWrite(*registry_, access_, target, memberPath, text);
                    !written) {
                    return written;
                }

                continue;
            }

            auto nested = StructLayoutIndex(member.value.type);
            if (!nested) {
                return Result<void>::Failure(nested.Error());
            }

            if (auto written =
                    WriteStructMembers(target, steps, depth + 1, nested.Value(), *child, defaults);
                !written) {
                return written;
            }

            continue;
        }

        // host 값 → 엔진 id(23장 27.15절 g5b-D3 — 검증은 CheckStructReferences가 먼저 했다).
        if (member.hostValue != ScriptHostValueKind::None) {
            FieldValue id(*allocator_);
            id.kind = member.value.kind;
            if (auto converted = HostValueToId(
                    member.hostValue, sparks::VmStructRefs(&value)[member.offset - scalars],
                    HostValueMemberLabel, id.guid);
                !converted) {
                return converted;
            }

            if (auto written = PathWrite(*registry_, access_, target, memberPath, id); !written) {
                return written;
            }

            continue;
        }

        if (member.bank == StructRefBank) {
            const uint64 handle = sparks::VmStructRefs(&value)[member.offset - scalars];
            // 기본 이미지: 객체는 null뿐이고 막 만든 값도 null이다(쓰지 않는다).
            if (defaults) {
                if (handle != 0) {
                    return Result<void>::Failure(ErrorCode::TypeMismatch);
                }

                continue;
            }

            FieldValue reference(*allocator_);
            reference.kind = member.value.kind;
            reference.reference =
                handle != 0 && Observable(handle) ? FromVm(handle) : ObjectHandle{};
            if (auto written = PathWrite(*registry_, access_, target, memberPath, reference);
                !written) {
                return written;
            }

            continue;
        }

        const uint64* slots = sparks::VmStructScalars(&value).Data() + member.offset;
        if (script_tags::TagValueOf(member.value) == script_tags::TagValueKind::Tag) {
            if (auto prepared = EnsureTagValues(); !prepared) {
                return prepared;
            }

            // Sparks `Tag` 멤버는 [번호]다(있음으로 본다).
            const uint64 pair[script_tags::TagSlots] = {member.plainTag ? uint64(1) : slots[0],
                                                        member.plainTag ? slots[0] : slots[1]};
            char label[script_tags::MemberLabelBytes];
            Guid id{};
            if (!GuidOfTagSlots(pair, script_tags::MemberLabel(member.field, Span<char>(label)),
                                id)) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            if (auto written = WriteTagAt(target, steps, depth + 1, id); !written) {
                return written;
            }

            continue;
        }

        const script_math::MathMirror* mirror = member.value.kind == ValueKind::Struct
                                                    ? script_math::FindMathMirror(member.value.type)
                                                    : nullptr;
        if (mirror != nullptr) {
            double values[script_math::MaxMathSlots] = {};
            if (!script_math::ValuesFromSlots(*mirror, slots, values)) {
                Log::Error(LogScriptHostStruct,
                           "Script struct member {Field} holds a math value the engine member "
                           "cannot take",
                           member.field);
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            if (auto written = WriteMathAt(target, steps, depth, *mirror, values); !written) {
                return written;
            }

            continue;
        }

        // 수학 Optional 멤버(23장 27.3절 g1-D4): 없음은 Reset, 있음은 unset일 때만 Emplace한 뒤
        // 잎마다 쓴다(이미 set이면 Emplace가 기본값으로 덮어 숨은 멤버를 잃는다 — WriteAggregate와
        // 같다).
        if (const script_math::MathMirror* inner = OptionalMathMirror(member.value, member.element);
            inner != nullptr) {
            bool present = false;
            double values[script_math::MaxMathSlots] = {};
            if (!OptionalSlotsValid(slots, member.slots, present) ||
                (present && !script_math::ValuesFromSlots(*inner, slots + 1, values))) {
                Log::Error(LogScriptHostStruct,
                           "Script struct member {Field} holds an optional math value the engine "
                           "member cannot take",
                           member.field);
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            if (!present) {
                if (auto reset = PathResetOptional(*registry_, access_, target, memberPath);
                    !reset) {
                    return reset;
                }

                continue;
            }

            auto set = PathIsOptionalSet(*registry_, access_, target, memberPath);
            if (!set) {
                return Result<void>::Failure(set.Error());
            }

            if (!set.Value()) {
                if (auto made = PathEmplaceOptional(*registry_, access_, target, memberPath);
                    !made) {
                    return made;
                }
            }

            if (auto written = WriteMathAt(target, steps, depth, *inner, values); !written) {
                return written;
            }

            continue;
        }

        // 단일 값 Optional 멤버: 표지 0·1, 없음은 모든 slot 0(Soft와 같은 규칙 — 12절 EI2f5e2).
        // 표지는 모양 대조가 아니라 여기서 본다 — 필드는 상자, 인자는 Invoke 전이라 실패해도 대상이
        // 바뀌지 않는다(상자 없이 제자리에 쓰는 경로가 생기면 모양 대조로 앞당긴다).
        if (member.value.kind == ValueKind::Optional) {
            bool present = false;
            const bool valid = OptionalSlotsValid(slots, member.slots, present);
            FieldValue optional(*allocator_);
            if (!valid || (present && !FromScalars(member.element, slots + 1, optional))) {
                Log::Error(LogScriptHostStruct,
                           "Script struct member {Field} holds an optional value the engine member "
                           "cannot take",
                           member.field);
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            optional.kind = member.element.kind;
            optional.type = member.element.type;
            optional.present = present;
            if (auto written = PathWrite(*registry_, access_, target, memberPath, optional);
                !written) {
                return written;
            }

            continue;
        }

        FieldValue scalar(*allocator_);
        if (!MemberFromScalars(member, slots, scalar)) {
            Log::Error(LogScriptHostStruct,
                       "Script struct member {Field} holds a value the engine member cannot take",
                       member.field);
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (auto written = PathWrite(*registry_, access_, target, memberPath, scalar); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptHost::WriteBoxedMember(const PathTarget& target, PropertyPath path,
                                          const PathTarget& source, const StructMember& member,
                                          const sparks::VmBuffer* child) noexcept {
    // 상자 멤버는 기본 값에서 분리한 상자를 VM 값으로 채워 제자리와 맞바꾼다(12절 EI2f8e3e2).
    // 대상은 struct 값 루트(필드 상자·임시 값)만이다: 게시된 객체 자리는 묶음 게시 구간이 필요하고,
    // 모양 불일치는 쓰기 도중에 드러나므로(변환이 본다) 버려도 되는 임시 값이어야 한다.
    if (target.GetKind() != PathTarget::Kind::Struct) {
        Log::Error(LogScriptHostStruct,
                   "Script struct member {Field} is a container written outside a struct value "
                   "root; only struct value targets take it",
                   member.field);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 원본은 멤버를 담은 struct 값 자신이다 — 경로는 멤버 한 단계다.
    DetachedValue box(*allocator_);
    const PathStep step{member.field};
    if (auto detached = PathDetach(*registry_, access_, source,
                                   PropertyPath{Span<const PathStep>(&step, 1)}, box);
        !detached) {
        return detached;
    }

    if (auto converted = member.box->fromVm(member.box->context, child, box.Value()); !converted) {
        return converted;
    }

    // 자기 참조 struct의 VM 값은 깊이 제한이 없다 — 엔진 깊이 한도(XF-D31)를 넘으면 Core가 붙이기를
    // 거부하고, 엔진 쪽 읽기·쓰기가 실패하는 원인을 여기서 남긴다.
    PreparedAttach prepared;
    PropertyPathFailure failure;
    if (auto located =
            PathPrepareAttach(*registry_, access_, target, path, box, prepared, &failure);
        !located) {
        if (located.Error() == ErrorCode::CapacityExceeded &&
            failure.reason == PropertyPathError::TooDeep) {
            Log::Error(LogScriptHostStruct,
                       "Script struct member {Field} holds a value nested deeper than the engine "
                       "struct depth limit {Limit}",
                       member.field, MaxStructDepth);
        }

        return located;
    }

    return prepared.Publish();
}

sparks::VmFaultKind ScriptHost::WriteStructField(sparks::VmHostCall& call, const Binding& binding,
                                                 const PathTarget& target) noexcept {
    if (call.Buffers().Size() == 0) {
        return Fault(call, binding, "read the script value window", ErrorCode::InvalidArgument);
    }

    const sparks::VmBuffer* value = call.Buffers()[0];
    if (!StructShapeMatches(value, binding.structLayout)) {
        return Fault(call, binding, "convert a script struct value", ErrorCode::TypeMismatch);
    }

    // 강한 참조를 담은 struct는 상자 없이 멤버마다 쓴다(12절 EI2f5f).
    if (LayoutHasStrongReference(binding.structLayout)) {
        return WriteReferenceStruct(call, binding, target, *value);
    }

    auto kind = FieldWriteKind(target, binding.member);
    if (!kind) {
        return Fault(call, binding, "write the field", kind.Error());
    }

    // aggregate는 같은 값 판정 없이 쓴다(경로 쓰기의 하위 경로·컨테이너 통지와 같다 — 비교 없이).
    AggregateSource source;
    source.structure = value;
    source.layout = binding.structLayout;
    return CommitAggregate(call, binding, target, (kind.Value() & SetterField) != 0, source);
}

bool ScriptHost::LayoutHasStrongReference(usize layout) noexcept {
    const uint32 memberCount = structLayouts_[layout].memberCount;
    for (uint32 at = 0; at < memberCount; ++at) {
        const StructMember member = structMembers_[structLayouts_[layout].firstMember + at];
        if (member.value.kind == ValueKind::ObjectReference) {
            return true;
        }

        if (member.bank == StructBufBank && member.value.kind == ValueKind::Struct &&
            script_tags::TagValueOf(member.value) == script_tags::TagValueKind::None) {
            auto nested = StructLayoutIndex(member.value.type);
            if (nested && LayoutHasStrongReference(nested.Value())) {
                return true;
            }
        }
    }

    return false;
}

Result<void> ScriptHost::CheckStructReferences(usize layout,
                                               const sparks::VmBuffer& value) noexcept {
    // 쓰기 전에 모든 멤버 값을 미리 변환·검증한다(12절 EI2f5f — 상자 없는 쓰기가 중간에 변환으로
    // 거부되지 않게): 참조는 살아 있으면 멤버의 기대 클래스(또는 파생)인지(죽은 handle은 null로
    // 쓴다 — VM 계약), 수·enum·Soft·수학 미러·Optional 표지는 엔진 형식으로 바꿀 수 있는지.
    const uint32 scalars = structLayouts_[layout].slots[0];
    const uint32 refs = structLayouts_[layout].slots[1];
    const uint32 memberCount = structLayouts_[layout].memberCount;
    for (uint32 at = 0; at < memberCount; ++at) {
        const StructMember member = structMembers_[structLayouts_[layout].firstMember + at];
        if (member.readOnly) {
            continue;
        }

        if (member.bank == StructScalarBank) {
            const uint64* slots = sparks::VmStructScalars(&value).Data() + member.offset;
            const script_math::MathMirror* mirror =
                member.value.kind == ValueKind::Struct
                    ? script_math::FindMathMirror(member.value.type)
                    : nullptr;
            bool valid = true;
            if (script_tags::TagValueOf(member.value) == script_tags::TagValueKind::Tag) {
                const uint64 pair[script_tags::TagSlots] = {member.plainTag ? uint64(1) : slots[0],
                                                            member.plainTag ? slots[0] : slots[1]};
                char label[script_tags::MemberLabelBytes];
                Guid id{};
                valid = EnsureTagValues() &&
                        GuidOfTagSlots(
                            pair, script_tags::MemberLabel(member.field, Span<char>(label)), id);
            } else if (mirror != nullptr) {
                double values[script_math::MaxMathSlots] = {};
                valid = script_math::ValuesFromSlots(*mirror, slots, values);
            } else if (const script_math::MathMirror* inner =
                           OptionalMathMirror(member.value, member.element);
                       inner != nullptr) {
                bool present = false;
                double values[script_math::MaxMathSlots] = {};
                valid = OptionalSlotsValid(slots, member.slots, present) &&
                        (!present || script_math::ValuesFromSlots(*inner, slots + 1, values));
            } else if (member.value.kind == ValueKind::Optional) {
                bool present = false;
                valid = OptionalSlotsValid(slots, member.slots, present);
                FieldValue scratch(*allocator_);
                valid = valid && (!present || FromScalars(member.element, slots + 1, scratch));
            } else {
                FieldValue scratch(*allocator_);
                valid = MemberFromScalars(member, slots, scratch);
            }

            if (!valid) {
                Log::Error(LogScriptHostStruct,
                           "Script struct member {Field} holds a value the engine member cannot "
                           "take",
                           member.field);
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            continue;
        }

        // host 값 멤버는 엔진 id로 바꿀 수 있어야 한다(23장 27.15절 g5b-D3 — host가 원인 로그).
        if (member.hostValue != ScriptHostValueKind::None) {
            Guid id{};
            if (!HostValueToId(member.hostValue,
                               sparks::VmStructRefs(&value)[member.offset - scalars],
                               HostValueMemberLabel, id)) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            continue;
        }

        if (member.bank == StructRefBank) {
            const uint64 handle = sparks::VmStructRefs(&value)[member.offset - scalars];
            if (handle == 0 || !Observable(handle) || member.value.type == TypeId{}) {
                continue;
            }

            auto lease = registry_->AcquireType(access_, FromVm(handle));
            // interface 대상은 구현 표다(12절 EI2f10 f10-D6).
            if (!lease || (!lease.Value().IsA(member.value.type) &&
                           !lease.Value().Implements(member.value.type))) {
                Log::Error(LogScriptHostStruct,
                           "Script struct member {Field} references an object that is not of the "
                           "member's class",
                           member.field);
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            continue;
        }

        if (member.bank == StructBufBank &&
            script_tags::TagValueOf(member.value) == script_tags::TagValueKind::TagSet) {
            char label[script_tags::MemberLabelBytes];
            Array<Guid> ids(*allocator_);
            const sparks::VmBuffer* child =
                sparks::VmStructChildAt(&value, member.offset - scalars - refs);
            if (auto converted = GuidsOfTagSet(
                    child, script_tags::MemberLabel(member.field, Span<char>(label)), ids);
                !converted) {
                return Result<void>::Failure(converted.Error() == ErrorCode::InvalidArgument
                                                 ? ErrorCode::TypeMismatch
                                                 : converted.Error());
            }

            continue;
        }

        if (member.bank == StructBufBank && member.value.kind == ValueKind::Struct) {
            auto nested = StructLayoutIndex(member.value.type);
            if (!nested) {
                return Result<void>::Failure(nested.Error());
            }

            const sparks::VmBuffer* child =
                sparks::VmStructChildAt(&value, member.offset - scalars - refs);
            if (auto checked = CheckStructReferences(nested.Value(), *child); !checked) {
                return checked;
            }
        }
    }

    return Result<void>::Success();
}

sparks::VmFaultKind ScriptHost::WriteReferenceStruct(sparks::VmHostCall& call,
                                                     const Binding& binding,
                                                     const PathTarget& target,
                                                     const sparks::VmBuffer& value) noexcept {
    // 강한 참조를 담은 struct는 상자로 분리할 수 없고 setter도 없다(12절 EI2f5f): 미리 검증한 뒤
    // 통지 묶음 하나 안에서 멤버마다 객체 경로로 쓴다. 안쪽 값 struct의 검증 hook은 멤버 쓰기
    // 중간에 거부할 수 있어(원자성) 받지 않는다 — 참조 struct 자신은 hook을 가질 수 없다(등록
    // 거부).
    auto lease = registry_->Types().AcquireValueType(binding.value.type, TypeKind::Struct);
    if (!lease) {
        return Fault(call, binding, "write the field", lease.Error());
    }

    if (lease.Value().StructOps().validateTree != nullptr) {
        return Fault(call, binding, "write a struct with a validated member",
                     ErrorCode::Unsupported);
    }

    if (auto checked = CheckStructReferences(binding.structLayout, value); !checked) {
        return Fault(call, binding, "convert a script struct value", checked.Error());
    }

    PathStep steps[MaxPropertyPathSteps];
    steps[0] = PathStep{binding.member};
    Result<void> written = Result<void>::Success();
    const bool staged = IsConstructionTarget(target);
    if (staged) {
        // 공개 전·Registry 밖 객체는 통지하지 않는다(EI2f9 재생·기록 모드).
        written = WriteStructMembers(target, steps, 1, binding.structLayout, value);
    } else {
        auto group = registry_->BeginNotifyGroup(access_);
        if (!group) {
            return Fault(call, binding, "write the field", group.Error());
        }

        written = WriteStructMembers(target, steps, 1, binding.structLayout, value);
        group.Value().End();
    }

    if (written) {
        return sparks::VmFaultKind::None;
    }

    // 미리 검증한 뒤에도 남는 실패(관찰자 Registry의 참조 키 예약 등 — 12절 한계)는 앞 멤버를 이미
    // 썼을 수 있다. 원인 로그에 드러낸다.
    Log::Error(LogScriptHostStruct,
               "Script assignment to engine reference struct field '{Member}' failed ({Error}); "
               "earlier members may already be written",
               binding.name, ErrorCodeName(written.Error()));

    // 값 거부(검증의 InvalidArgument)는 B33 경고 뒤 이어 간다(기본값 재생은 실패).
    if (written.Error() == ErrorCode::InvalidArgument && !staged) {
        Log::Warning(LogScriptHostStruct,
                     "Script assignment to engine field '{Member}' was rejected ({Error}); the "
                     "field keeps its value",
                     binding.name, ErrorCodeName(written.Error()));
        return sparks::VmFaultKind::None;
    }

    return Fault(call, binding, "write the field", written.Error());
}

Result<void> ScriptHost::ReadMathAt(const PathTarget& source, PathStep* steps, usize depth,
                                    const script_math::MathMirror& mirror,
                                    double* values) noexcept {
    auto ids = MathLeafIds(mirror);
    if (!ids) {
        return Result<void>::Failure(ids.Error());
    }

    for (uint32 leaf = 0; leaf < mirror.slots; ++leaf) {
        const Guid* entry = ids.Value() + leaf * script_math::MaxLeafDepth;
        usize count = depth + 1;
        steps[count++] = PathStep{entry[0]};
        if (!(entry[1] == Guid{})) {
            steps[count++] = PathStep{entry[1]};
        }

        FieldValue value(*allocator_);
        if (auto read = PathRead(*registry_, access_, source,
                                 PropertyPath{Span<const PathStep>(steps, count)}, value);
            !read) {
            return read;
        }

        values[leaf] = value.kind == ValueKind::Float32 ? value.float32 : value.float64;
    }

    return Result<void>::Success();
}

Result<void> ScriptHost::WriteMathAt(const PathTarget& target, PathStep* steps, usize depth,
                                     const script_math::MathMirror& mirror,
                                     const double* values) noexcept {
    auto ids = MathLeafIds(mirror);
    if (!ids) {
        return Result<void>::Failure(ids.Error());
    }

    for (uint32 leaf = 0; leaf < mirror.slots; ++leaf) {
        const Guid* entry = ids.Value() + leaf * script_math::MaxLeafDepth;
        usize count = depth + 1;
        steps[count++] = PathStep{entry[0]};
        if (!(entry[1] == Guid{})) {
            steps[count++] = PathStep{entry[1]};
        }

        FieldValue component(*allocator_);
        if (mirror.narrow) {
            component.kind = ValueKind::Float32;
            component.float32 = static_cast<float>(values[leaf]);
        } else {
            component.kind = ValueKind::Float64;
            component.float64 = values[leaf];
        }

        if (auto written = PathWrite(*registry_, access_, target,
                                     PropertyPath{Span<const PathStep>(steps, count)}, component);
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

bool ScriptHost::MemberFromScalars(const StructMember& member, const uint64* slots,
                                   FieldValue& out) noexcept {
    // ClassRef 멤버는 멤버 slot 수(1·2)로 읽는다(23장 27.9절 g4c1-D3).
    if (member.value.kind == ValueKind::ClassReference) {
        out.kind = ValueKind::ClassReference;
        return ClassOfSlots(slots, member.slots, StructMemberLabel, out.guid);
    }

    // Soft 멤버도 멤버 slot 수(2·3)로 읽는다(25장 29.30절 c3-D2).
    if (member.value.kind == ValueKind::SoftObjectReference &&
        member.hostValue == ScriptHostValueKind::None) {
        out.kind = ValueKind::SoftObjectReference;
        out.string.Clear();
        return SoftOfSlots(slots, member.slots, StructMemberLabel, out.guid);
    }

    if (member.value.kind == ValueKind::Name) {
        out.kind = ValueKind::Name;
        return NameFromSlots(slots, out.name);
    }

    return FromScalars(member.value, slots, out);
}

} // namespace rocks
