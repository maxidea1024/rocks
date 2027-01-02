#include "EditReplaceWeak.h"
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PropertyPathInternal.h"

#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Platform/Fatal.h>

// 참조 교체의 weak 단계다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.36절 EI6c2c — UE
// FArchiveReplaceObjectRef가 FWeakObjectPtr까지 바꾸는 것에 대응). weak는 GC 간선이 아니므로 살아
// 있는 객체를 모두 돌고(CollectObjects), weak를 담을 수 있는 최상위 필드를 값 상자로 분리해 경로
// 연산으로 weak 자리를 찾아 바꾼다. 게시는 호출자(ReplaceReferences)의 ApplyUndo다.
namespace rocks::detail {

namespace {

inline constexpr LogCategory LogWeakReplace{"Object.Replace"};

// 필드가 weak를 담을 수 있는지다(c2c-D2): 값·원소가 weak, weak를 담은 struct 값·원소,
// InstancedStruct·PropertyBag 값·원소(내용 타입은 값마다 본다 — 리플렉션 B9n4). 이벤트 필드는
// 값이 아니다. weak는 Set 원소·Map 키·Optional 단일 값에 올 수 없고 struct도 Set 원소가 될 수
// 없다(성질 표).
bool MayHoldWeakReference(const FieldSchema& field, StructView target) noexcept {
    if (IsEventField(field)) {
        return false;
    }

    const ValueKind value = field.value.kind;
    const ValueKind element = field.element.kind;
    if (value == ValueKind::WeakObjectReference || element == ValueKind::WeakObjectReference ||
        value == ValueKind::InstancedStruct || element == ValueKind::InstancedStruct ||
        value == ValueKind::PropertyBag || element == ValueKind::PropertyBag) {
        return true;
    }

    if (value == ValueKind::Struct || element == ValueKind::Struct) {
        return !target.IsEmpty() && target.ContainsWeakReference();
    }

    return false;
}

// weak handle 하나의 교체 함수다(같은 handle을 돌려주면 바꾸지 않는다).
using WeakReplaceFunction = ObjectHandle (*)(void* user, ObjectHandle handle) noexcept;

// 최상위 필드 하나의 weak 자리 순회다. 시작 위치(상자 또는 객체)의 경로 연산으로 struct 멤버·배열
// 원소·Map 값·Optional<struct>·InstancedStruct 내용으로 내려가며 weak 값을 교체 함수가 다른
// handle로 바꾸면 세고, 교체 모드면 그 handle을 쓴다(상자 위 PathWrite — 대상 생존·기대 타입
// 검사, null은 지우기).
class WeakReferenceWalker {
public:
    WeakReferenceWalker(ObjectRegistry& registry, const ObjectAccessContext& access,
                        WeakReplaceFunction map, void* user, Allocator& allocator) noexcept
        : registry_(registry), access_(access), map_(map), user_(user), allocator_(allocator),
          wires_(allocator), keys_(allocator), target_(ObjectHandle{}) {
    }

    WeakReferenceWalker(const WeakReferenceWalker&) = delete;
    WeakReferenceWalker& operator=(const WeakReferenceWalker&) = delete;

    // target에서 field(최상위 — fieldStruct는 그 대상 struct)의 weak를 돌아 from을 가리킨 수를
    // 돌려준다. replace면 그 자리에 to를 쓴다.
    Result<uint32> Walk(const PathTarget& target, const FieldSchema& field, StructView fieldStruct,
                        bool replace) noexcept {
        // key 단계는 경로 단계마다 하나까지다 — 상한만큼 잡아 두면 순회 중 key 목록이 옮겨지지
        // 않는다(PathKey가 wire 버퍼를 빌린다).
        const Result<void> reserved[] = {wires_.TryReserve(MaxPropertyPathSteps),
                                         keys_.TryReserve(MaxPropertyPathSteps)};
        for (const Result<void>& step : reserved) {
            if (!step) {
                return Result<uint32>::Failure(step.Error());
            }
        }

        target_ = target;
        replace_ = replace;
        hits_ = 0;
        depth_ = 0;
        keys_.Clear();
        wires_.Clear();
        Push(field.id);
        Result<void> visited = VisitValue(field, fieldStruct);
        depth_ = 0;
        keys_.Clear();
        wires_.Clear();
        if (!visited) {
            return Result<uint32>::Failure(visited.Error());
        }

        return Result<uint32>::Success(hits_);
    }

private:
    PropertyPath Path() const noexcept {
        return PropertyPath{Span<const PathStep>(steps_, depth_), keys_.View()};
    }

    void Push(Guid field) noexcept {
        // 단계 수는 struct 깊이 상한(MaxStructDepth)이 막는다 — 넘으면 등록 검증이 어긋난 것이다.
        if (depth_ == MaxPropertyPathSteps) {
            platform::Fatal("Weak reference walk exceeded the property path step limit");
        }

        steps_[depth_++] = PathStep{field};
    }

    void Pop() noexcept {
        --depth_;
    }

    void SetIndex(usize index) noexcept {
        PathStep& last = steps_[depth_ - 1];
        last.selector = PathSelector::Index;
        last.index = static_cast<uint32>(index);
    }

    Result<void> SetKey(const FieldValue& key) noexcept {
        ClearSelector();
        Array<uint8> wire(allocator_);
        if (auto made = AppendValuePathKey(registry_.Names(), allocator_, key, wire); !made) {
            return made;
        }

        // 자리는 Walk가 상한만큼 잡았다. wire는 옮겨도 버퍼가 그대로라 key view가 유효하다.
        static_cast<void>(wires_.TryPushBack(Move(wire)));
        static_cast<void>(keys_.TryPushBack(PathKey{key.kind, wires_[wires_.Size() - 1].View()}));
        PathStep& last = steps_[depth_ - 1];
        last.selector = PathSelector::Key;
        last.index = static_cast<uint32>(keys_.Size() - 1);
        return Result<void>::Success();
    }

    void ClearSelector() noexcept {
        PathStep& last = steps_[depth_ - 1];
        if (last.selector == PathSelector::Key) {
            // 끝 key는 늘 있다.
            static_cast<void>(keys_.TryPopBack());
            static_cast<void>(wires_.TryPopBack());
        }

        last.selector = PathSelector::None;
        last.index = 0;
    }

    Result<void> VisitValue(const FieldSchema& field, StructView view) noexcept {
        switch (field.value.kind) {
        case ValueKind::WeakObjectReference:
            return VisitLeaf();
        case ValueKind::Struct:
            return VisitStruct(view);
        case ValueKind::InstancedStruct:
        case ValueKind::PropertyBag:
            return VisitInstanced();
        case ValueKind::Optional: {
            // Optional 단일 값에는 weak가 올 수 없다 — 값 struct만 본다.
            if (field.element.kind != ValueKind::Struct) {
                return Result<void>::Success();
            }

            auto set = PathIsOptionalSet(registry_, access_, target_, Path());
            if (!set) {
                return Result<void>::Failure(set.Error());
            }

            return set.Value() ? VisitStruct(view) : Result<void>::Success();
        }
        case ValueKind::Array:
        case ValueKind::StaticArray: {
            usize count = field.maxElements;
            if (field.value.kind == ValueKind::Array) {
                auto counted = PathCount(registry_, access_, target_, Path());
                if (!counted) {
                    return Result<void>::Failure(counted.Error());
                }

                count = counted.Value();
            }

            for (usize index = 0; index < count; ++index) {
                SetIndex(index);
                if (auto visited = VisitElement(field, view); !visited) {
                    ClearSelector();
                    return visited;
                }
            }

            ClearSelector();
            return Result<void>::Success();
        }
        case ValueKind::Map: {
            Array<FieldValue> keys(allocator_);
            if (auto read = PathReadKeys(registry_, access_, target_, Path(), keys); !read) {
                return read;
            }

            for (const FieldValue& key : keys) {
                if (auto selected = SetKey(key); !selected) {
                    return selected;
                }

                auto visited = VisitElement(field, view);
                ClearSelector();
                if (!visited) {
                    return visited;
                }
            }

            return Result<void>::Success();
        }
        default:
            return Result<void>::Success();
        }
    }

    // 배열 원소·Map 값 하나다(지금 경로의 선택자가 그 자리를 가리킨다).
    Result<void> VisitElement(const FieldSchema& field, StructView view) noexcept {
        switch (field.element.kind) {
        case ValueKind::WeakObjectReference:
            return VisitLeaf();
        case ValueKind::Struct:
            return VisitStruct(view);
        case ValueKind::InstancedStruct:
        case ValueKind::PropertyBag:
            return VisitInstanced();
        default:
            return Result<void>::Success();
        }
    }

    Result<void> VisitStruct(StructView view) noexcept {
        const TypeSchema& schema = view.Schema();
        for (usize index = 0; index < schema.fields.Size(); ++index) {
            const FieldSchema& member = schema.fields[index];
            const StructView memberStruct = view.FieldStruct(index);
            if (!MayHoldWeakReference(member, memberStruct)) {
                continue;
            }

            Push(member.id);
            Result<void> visited = VisitValue(member, memberStruct);
            Pop();
            if (!visited) {
                return visited;
            }
        }

        return Result<void>::Success();
    }

    // InstancedStruct는 지금 담긴 struct의 멤버를 본다(비었거나 weak가 없는 타입이면 없다).
    // PropertyBag도 같다 — 담긴 타입은 배치 struct이고 멤버 단계는 서술 id다(리플렉션 B9n4).
    Result<void> VisitInstanced() noexcept {
        auto type = PathReadInstancedType(registry_, access_, target_, Path());
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (!type.Value().IsValid()) {
            return Result<void>::Success();
        }

        const TypeLease& lease = type.Value();
        const StructView view = lease.Struct();
        return view.ContainsWeakReference() ? VisitStruct(view) : Result<void>::Success();
    }

    Result<void> VisitLeaf() noexcept {
        FieldValue value(allocator_);
        if (auto read = PathRead(registry_, access_, target_, Path(), value); !read) {
            return read;
        }

        if (value.kind != ValueKind::WeakObjectReference || value.reference.IsNull()) {
            return Result<void>::Success();
        }

        const ObjectHandle to = map_(user_, value.reference);
        if (to == value.reference) {
            return Result<void>::Success();
        }

        ++hits_;
        if (!replace_) {
            return Result<void>::Success();
        }

        FieldValue next(allocator_);
        next.kind = ValueKind::WeakObjectReference;
        next.reference = to;
        return PathWrite(registry_, access_, target_, Path(), next);
    }

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    WeakReplaceFunction map_;
    void* user_;
    Allocator& allocator_;
    Array<Array<uint8>> wires_;
    Array<PathKey> keys_;
    PathTarget target_;
    PathStep steps_[MaxPropertyPathSteps]{};
    usize depth_ = 0;
    uint32 hits_ = 0;
    bool replace_ = false;
};

} // namespace

} // namespace rocks::detail

namespace rocks {

Result<void> CollectWeakEdits(ObjectRegistry& registry, const ObjectAccessContext& access,
                              Span<const ObjectReplacement> table, ReferenceFieldFilter filter,
                              void* user, Array<FieldValueEdit>& out, bool& unsupported) noexcept {
    Allocator& allocator = registry.ObjectAllocator();
    Array<ObjectHandle> objects(allocator);
    if (auto listed = registry.CollectObjects(access, objects); !listed) {
        return listed;
    }

    const usize before = out.Size();
    const auto fail = [&](ErrorCode error) noexcept {
        while (out.Size() > before) {
            static_cast<void>(out.TryPopBack());
        }

        return Result<void>::Failure(error);
    };

    detail::WeakReferenceWalker walker(registry, access, &detail::ReplaceFromSortedTable, &table,
                                       allocator);
    for (const ObjectHandle object : objects) {
        // 곧 사라질 from 객체 안의 weak는 둔다.
        if (detail::FindReplacement(table, object) != table.Size()) {
            continue;
        }

        auto lease = registry.AcquireType(access, object);
        if (!lease) {
            return fail(lease.Error());
        }

        const TypeLease& type = lease.Value();
        const auto& fields = type.Schema().fields;
        for (usize index = 0; index < fields.Size(); ++index) {
            const FieldSchema& field = fields[index];
            const StructView fieldStruct = type.FieldStruct(index);
            if (!detail::MayHoldWeakReference(field, fieldStruct) || type.IsExternalField(index) ||
                (filter != nullptr && !filter(user, object, field.id))) {
                continue;
            }

            auto box = UniquePtr<DetachedValue>::TryMake(allocator, allocator);
            if (!box) {
                return fail(box.Error());
            }

            auto captured = CaptureUndoValue(registry, access, object, field.id, *box.Value());
            if (!captured) {
                if (captured.Error() != ErrorCode::Unsupported) {
                    return fail(captured.Error());
                }

                // 기록할 수 없는 필드(강한 참조를 담은 struct)는 객체 위에서 보기만 한다(c2c-D4).
                auto seen = walker.Walk(PathTarget(object), field, fieldStruct, false);
                if (!seen) {
                    return fail(seen.Error());
                }

                if (seen.Value() != 0) {
                    Log::Warning(detail::LogWeakReplace,
                                 "Object #{Slot} holds {Count} weak reference(s) to a replaced "
                                 "object inside a field that also holds strong references; the "
                                 "references are not replaced",
                                 object.slot, seen.Value());
                    unsupported = true;
                }

                continue;
            }

            box.Value()->AcceptReadOnlyWrites();
            auto replaced = walker.Walk(PathTarget::Value(*box.Value()), field, fieldStruct, true);
            if (!replaced) {
                return fail(replaced.Error());
            }

            if (replaced.Value() == 0) {
                continue;
            }

            if (auto pushed = out.TryPushBack(
                    FieldValueEdit{object, field.id, Move(box.Value()), replaced.Value()});
                !pushed) {
                return fail(pushed.Error());
            }
        }
    }

    return Result<void>::Success();
}

Result<usize> ReplaceUndoValueHandles(
    ObjectRegistry& registry, const ObjectAccessContext& access, DetachedValue& box,
    ObjectHandle (*replace)(void* user, ObjectHandle handle) noexcept, void* user) noexcept {
    if (replace == nullptr) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    if (box.IsEmpty() || box.Field() == nullptr) {
        return Result<usize>::Success(0);
    }

    const FieldSchema& field = *box.Field();
    const StructView fieldStruct = detail::PathRunner::BoxStruct(box);
    if (!detail::MayHoldWeakReference(field, fieldStruct)) {
        return Result<usize>::Success(0);
    }

    // 기록 상자의 되쓰기는 ReadOnly 자리도 바꾼다 — 순회 동안만 받고 원래대로 둔다.
    const bool acceptedReadOnly = box.AcceptsReadOnlyWrites();
    box.AcceptReadOnlyWrites();
    detail::WeakReferenceWalker walker(registry, access, replace, user, registry.ObjectAllocator());
    auto replaced = walker.Walk(PathTarget::Value(box), field, fieldStruct, true);
    detail::PathRunner::SetAcceptsReadOnly(box, acceptedReadOnly);
    if (!replaced) {
        return Result<usize>::Failure(replaced.Error());
    }

    return Result<usize>::Success(replaced.Value());
}

} // namespace rocks

#endif
