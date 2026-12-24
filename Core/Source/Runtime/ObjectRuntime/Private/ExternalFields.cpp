#include "ExternalFields.h"

#include <Object/ConstructionContext.h>
#include <Object/ExternalFieldOps.h>
#include <Object/FieldCodec.h>
#include <Object/FieldEncodeContext.h>
#include <Object/ObjectRegistry.h>

// 객체 밖 필드의 등록 검증과 값 단위 dispatcher다(Docs/Design/ExternalFieldStorage.ko.md XF-D4·
// XF-D5·XF-D7·XF-D13). dispatcher는 필드 형식 상자를 만들어 host load·store로 주고받는다(XF3a).
namespace rocks::detail {

namespace {

// 상자 내장 저장소 크기다(넘는 형식은 allocator로 할당한다).
constexpr usize ExternalBoxInlineBytes = 64;
constexpr usize ExternalBoxInlineAlignment = 16;

// 필드 형식 값 하나의 임시 상자다(slot->value로 만들고 소멸한다).
class ExternalBox {
public:
    ExternalBox(const RuntimeValueOps& ops, Allocator& allocator) noexcept
        : ops_(ops), allocator_(allocator) {
    }

    ExternalBox(const ExternalBox&) = delete;
    ExternalBox& operator=(const ExternalBox&) = delete;

    ~ExternalBox() {
        if (value_ == nullptr) {
            return;
        }

        ops_.destroy(value_);
        if (heap_) {
            static_cast<void>(allocator_.Deallocate(value_));
        }
    }

    Result<void*> Make() noexcept {
        if (ops_.size <= ExternalBoxInlineBytes && ops_.alignment <= ExternalBoxInlineAlignment) {
            value_ = inline_;
        } else {
            auto memory = allocator_.Allocate(ops_.size, ops_.alignment);
            if (!memory) {
                return Result<void*>::Failure(memory.Error());
            }

            value_ = memory.Value();
            heap_ = true;
        }

        if (auto made = ConstructValue(ops_, value_, allocator_); !made) {
            if (heap_) {
                static_cast<void>(allocator_.Deallocate(value_));
                heap_ = false;
            }

            value_ = nullptr;
            return Result<void*>::Failure(made.Error());
        }

        return Result<void*>::Success(value_);
    }

private:
    const RuntimeValueOps& ops_;
    Allocator& allocator_;
    alignas(ExternalBoxInlineAlignment) uint8 inline_[ExternalBoxInlineBytes] = {};
    void* value_ = nullptr;
    bool heap_ = false;
};

// 상자 값을 준비·확정 두 단계로 넣는다(XF-D13 — 단일 쓰기는 두 단계를 바로 잇는다).
Result<void> StoreBox(const RuntimeExternalFieldOps& external, const ExternalFieldTarget& target,
                      void* box) noexcept {
    PreparedExternalStore prepared;
    if (auto ready = external.prepareStore(external, target, box, prepared); !ready) {
        return ready;
    }

    external.commitStore(external, prepared);
    external.discardStore(external, prepared);
    return Result<void>::Success();
}

} // namespace

bool IsValidExternalField(const FieldSchema& field, const RuntimeFieldOps& ops) noexcept {
    const RuntimeExternalFieldOps* external = ops.external;
    if (external == nullptr) {
        return false;
    }

    // 객체 안 접근 칸은 비어 있어야 한다 — 값 단위 칸은 등록이 dispatcher로 채운다.
    if (ops.read || ops.write || ops.writeStaged || ops.readStaged || ops.encode || ops.decode ||
        ops.path || ops.storage || ops.setter || ops.getter || ops.apply || ops.container ||
        ops.onReplicated || ops.assignReference) {
        return false;
    }

    const RuntimeParameterOps* slot = external->slot;
    if (!slot || !slot->value || !slot->value->construct || !slot->value->destroy ||
        !external->encodeValue || !external->decodeValue || !external->load ||
        !external->prepareStore || !external->commitStore || !external->discardStore) {
        return false;
    }

    // 단일 값은 FieldValue 변환이 있고, aggregate는 변환 없이 상자 진입으로만 들어간다.
    const bool aggregate = FieldIsAggregate(field);
    const bool convertible = slot->read != nullptr && slot->write != nullptr;
    const bool converterless = slot->read == nullptr && slot->write == nullptr;
    if (aggregate ? (!converterless || !external->enter) : !convertible) {
        return false;
    }

    // 형식 지움 상자(XF-D15·XF-D17·XF-D18·XF-D20)는 상자 native 키로 가린다. 각 상자는 맞는 필드
    // 모양과 함수표 표지(valueNativeType — enum 대상은 ErasedValueNativeType, struct 대상은 그
    // 레코드 native)·inner(struct 내부 값 연산)를 함께 가져야 하고, 고정 형식 상자는 형식 지움
    // 표지·inner를 갖지 않는다.
    const void* box = slot->value->nativeType;
    const bool erasedMark = ops.valueNativeType == ErasedValueNativeType();
    const bool erasedKeyMark = ops.keyNativeType == ErasedValueNativeType();
    const RuntimeValueOps* inner = external->inner;
    if (box == ErasedValueNativeType()) {
        if (!erasedMark || aggregate || inner != nullptr) {
            return false;
        }
    } else if (box == ErasedOptionalStructNativeType()) {
        if (inner == nullptr || field.value.kind != ValueKind::Optional ||
            field.element.kind != ValueKind::Struct || inner->nativeType != ops.valueNativeType) {
            return false;
        }
    } else if (box == ErasedArrayNativeType()) {
        const bool structure = field.element.kind == ValueKind::Struct;
        if (field.value.kind != ValueKind::Array ||
            (field.element.kind != ValueKind::Enum && !structure) ||
            (structure ? inner == nullptr || inner->nativeType != ops.valueNativeType
                       : inner != nullptr || !erasedMark)) {
            return false;
        }
    } else if (box == ErasedMapNativeType()) {
        // Set 원소(element)·Map 키(key)·Map 값(element) 표지(19절): enum이면 형식 지움 표지, Map 값
        // struct면 inner와 그 native, 그 밖은 표지·inner 없음.
        const bool set = field.value.kind == ValueKind::Set;
        if (!set && field.value.kind != ValueKind::Map) {
            return false;
        }

        if (set) {
            if (inner != nullptr || erasedKeyMark ||
                (field.element.kind == ValueKind::Enum) != erasedMark ||
                (!erasedMark && ops.valueNativeType != nullptr)) {
                return false;
            }
        } else {
            const bool keyEnum = field.key.kind == ValueKind::Enum;
            const bool structure = field.element.kind == ValueKind::Struct;
            const bool valueEnum = field.element.kind == ValueKind::Enum;
            if (keyEnum != erasedKeyMark || (!keyEnum && ops.keyNativeType != nullptr)) {
                return false;
            }

            if (structure ? inner == nullptr || inner->nativeType != ops.valueNativeType
                          : inner != nullptr || valueEnum != erasedMark ||
                                (!valueEnum && ops.valueNativeType != nullptr)) {
                return false;
            }
        }
    } else if (erasedMark || erasedKeyMark || inner != nullptr) {
        return false;
    }

    // Registry 참조를 담는 형식은 둘 수 없다 — 스크립트 상태는 GC root가 아니다(XF-D5). Event
    // 필드는 바인딩·발행 thunk가 객체 메모리의 Event를 가정하고(후속), EditorOnly는 에디터·게임
    // 빌드의 host 필드 집합을 가른다(SL이 편집 전용 스크립트 필드를 정할 때까지 거부).
    return field.kind != FieldKind::ObjectReference && field.kind != FieldKind::Event &&
           !HasFlag(field.flags, FieldFlags::EditorOnly) &&
           field.value.kind != ValueKind::ObjectReference &&
           field.element.kind != ValueKind::ObjectReference;
}

void BindExternalDispatch(RuntimeFieldOps& ops) noexcept {
    ops.read = &ExternalRead;
    ops.readStaged = &ExternalReadStaged;
    ops.writeStaged = &ExternalWriteStaged;
    ops.encode = &ExternalEncode;
    ops.decode = &ExternalDecode;
}

Result<void> ExternalRead(const RuntimeFieldOps& self, ObjectRegistry& registry,
                          const ObjectAccessContext& access, ObjectHandle handle,
                          FieldValue& out) noexcept {
    const RuntimeExternalFieldOps& external = *self.external;
    // 읽기 Borrow와 encode 고정 아래에서 host가 상자를 채운다(생성 read와 같은 규칙 — 소유
    // 스레드·문맥은 Resolve가 본다).
    auto borrowed = registry.Resolve<Object>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    if (auto live = borrowed.Value().Get(); !live) {
        return Result<void>::Failure(live.Error());
    }

    auto pin = registry.PinForEncode(access, handle);
    if (!pin) {
        return Result<void>::Failure(pin.Error());
    }

    ExternalBox box(*external.slot->value, registry.ObjectAllocator());
    auto made = box.Make();
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const ExternalFieldTarget target{&registry, &access, nullptr, handle};
    if (auto loaded = external.load(external, target, made.Value()); !loaded) {
        return loaded;
    }

    FieldValue candidate(out.GetAllocator());
    if (auto read = external.slot->read(made.Value(), candidate); !read) {
        return read;
    }

    // 할당 콜백이 owner를 파괴 요청했다면 out을 게시하지 않는다(생성 read와 같다).
    if (auto still = borrowed.Value().Get(); !still) {
        return Result<void>::Failure(still.Error());
    }

    pin.Value().Reset();
    out = Move(candidate);
    return Result<void>::Success();
}

Result<void> ExternalReadStaged(const RuntimeFieldOps& self, ConstructionContext& construction,
                                ObjectHandle handle, FieldValue& out) noexcept {
    const RuntimeExternalFieldOps& external = *self.external;
    if (auto staged = construction.Get<Object>(handle); !staged) {
        return Result<void>::Failure(staged.Error());
    }

    ObjectRegistry& registry = construction.Registry();
    ExternalBox box(*external.slot->value, registry.ObjectAllocator());
    auto made = box.Make();
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const ExternalFieldTarget target{&registry, &construction.Access(), &construction, handle};
    if (auto loaded = external.load(external, target, made.Value()); !loaded) {
        return loaded;
    }

    return external.slot->read(made.Value(), out);
}

Result<void> ExternalWriteStaged(const RuntimeFieldOps& self, ConstructionContext& construction,
                                 ObjectHandle handle, const FieldValue& value) noexcept {
    const RuntimeExternalFieldOps& external = *self.external;
    if (auto staged = construction.GetForWrite<Object>(handle); !staged) {
        return Result<void>::Failure(staged.Error());
    }

    ObjectRegistry& registry = construction.Registry();
    ExternalBox box(*external.slot->value, registry.ObjectAllocator());
    auto made = box.Make();
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 값 변환·검사(정수 폭·Name 토큰 등)는 함수 칸과 같은 slot write가 한다. weak 참조 칸은
    // 그 트랜잭션의 공개 전 대상도 받는 staged 변환이다(slot writeStaged).
    Result<void> converted =
        external.slot->writeStaged != nullptr
            ? external.slot->writeStaged(construction, made.Value(), value,
                                         registry.ObjectAllocator())
            : external.slot->write(registry, construction.Access(), made.Value(), value,
                                   registry.ObjectAllocator());
    if (!converted) {
        return converted;
    }

    const ExternalFieldTarget target{&registry, &construction.Access(), &construction, handle};
    return StoreBox(external, target, made.Value());
}

Result<uint32> ExternalEncode(const RuntimeFieldOps& self, ObjectRegistry* registry,
                              const ObjectAccessContext& access, ObjectHandle handle,
                              ArchiveWriter& payload, FieldEncodeContext& context) noexcept {
    const RuntimeExternalFieldOps& external = *self.external;
    // 대상 모드: 원본(클래스 기본값 레코드 — Registry 밖, handle null), staged(그래프 로드의
    // Required 실효 값 검사), 게시.
    ExternalFieldTarget target;
    Allocator* allocator = nullptr;
    if (context.RawSource() != nullptr) {
        allocator = &context.Scratch();
    } else if (ConstructionContext* staged = context.StagedSource()) {
        if (auto live = staged->Get<Object>(handle); !live) {
            return Result<uint32>::Failure(live.Error());
        }

        target = {&staged->Registry(), &staged->Access(), staged, handle};
        allocator = &staged->Registry().ObjectAllocator();
    } else {
        // 게시 대상의 encode 고정은 호출자(그래프 저장·FindChangedFields)가 쥔다.
        if (registry == nullptr) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }

        auto borrowed = registry->Resolve<Object>(access, handle);
        if (!borrowed) {
            return Result<uint32>::Failure(borrowed.Error());
        }

        if (auto live = borrowed.Value().Get(); !live) {
            return Result<uint32>::Failure(live.Error());
        }

        target = {registry, &access, nullptr, handle};
        allocator = &registry->ObjectAllocator();
    }

    ExternalBox box(*external.slot->value, *allocator);
    auto made = box.Make();
    if (!made) {
        return Result<uint32>::Failure(made.Error());
    }

    if (auto loaded = external.load(external, target, made.Value()); !loaded) {
        // 원본 모드(클래스 기본값 레코드)에서 host가 초기값을 주지 못하면 레코드 없는 타입이다
        // (XF-D10 — 문맥이 이유를 남긴다).
        if (context.RawSource() != nullptr && loaded.Error() == ErrorCode::Unsupported) {
            context.ReportExternalDefaultsUnavailable();
        }

        return Result<uint32>::Failure(loaded.Error());
    }

    return external.encodeValue(external, made.Value(), payload, context);
}

Result<void> ExternalDecode(const RuntimeFieldOps& self, ConstructionContext* construction,
                            ObjectHandle handle, const FieldView& field,
                            FieldDecodeContext& context) noexcept {
    const RuntimeExternalFieldOps& external = *self.external;
    // 1단계(construction 없음)는 값 없이 해석·검증만 하고(host를 부르지 않는다), 2단계는 그
    // 트랜잭션 기준으로 상자에 해석한 값을 staged 객체에 넣는다.
    if (construction == nullptr) {
        return external.decodeValue(external, nullptr, handle, nullptr, field, context);
    }

    if (auto staged = construction->GetForWrite<Object>(handle); !staged) {
        return Result<void>::Failure(staged.Error());
    }

    ExternalBox box(*external.slot->value, construction->Registry().ObjectAllocator());
    auto made = box.Make();
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto decoded =
            external.decodeValue(external, construction, handle, made.Value(), field, context);
        !decoded) {
        return decoded;
    }

    if (auto staged = construction->GetForWrite<Object>(handle); !staged) {
        return Result<void>::Failure(staged.Error());
    }

    const ExternalFieldTarget target{&construction->Registry(), &construction->Access(),
                                     construction, handle};
    return StoreBox(external, target, made.Value());
}

Result<void> ExternalWrite(const RuntimeFieldOps& self, ObjectRegistry& registry,
                           const ObjectAccessContext& access, ObjectHandle handle,
                           const FieldValue& value) noexcept {
    const RuntimeExternalFieldOps& external = *self.external;
    // 쓰기 Borrow(encode 고정 중이면 Busy, 변경 표지를 올린다)를 얻은 뒤 encode 고정을 쥐고
    // 변환·준비·확정한다 — 할당 콜백·host 준비 안의 같은 객체 쓰기는 Busy다(생성 쓰기와 같다). 상자
    // 소멸(옛 값 반환)은 고정을 푼 뒤다.
    auto borrowed = registry.ResolveForWrite<Object>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    if (auto live = borrowed.Value().Get(); !live) {
        return Result<void>::Failure(live.Error());
    }

    ExternalBox box(*external.slot->value, registry.ObjectAllocator());
    auto pin = registry.PinForEncode(access, handle);
    if (!pin) {
        return Result<void>::Failure(pin.Error());
    }

    auto made = box.Make();
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto converted =
            external.slot->write(registry, access, made.Value(), value, registry.ObjectAllocator());
        !converted) {
        return converted;
    }

    const ExternalFieldTarget target{&registry, &access, nullptr, handle};
    PreparedExternalStore prepared;
    if (auto ready = external.prepareStore(external, target, made.Value(), prepared); !ready) {
        return ready;
    }

    // 할당 콜백이 owner를 파괴 요청했다면 넣지 않는다(준비를 버린다).
    if (auto still = borrowed.Value().Get(); !still) {
        external.discardStore(external, prepared);
        return Result<void>::Failure(still.Error());
    }

    external.commitStore(external, prepared);
    pin.Value().Reset();
    // 옛 host 값(확정이 prepared로 옮겼다)은 고정 밖에서 거둔다.
    external.discardStore(external, prepared);
    return Result<void>::Success();
}

} // namespace rocks::detail
