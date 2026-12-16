#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/PropertyBagFixture.generated.h>
#include <ReflectionTestFixtures/WeakObjectRefFixture.generated.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyBag.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// weak 참조 교체 시험이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.36절 EI6c2c):
// ObjectRegistry::CollectObjects의 순회와 ReplaceReferences가 weak 자리(최상위·배열 원소·Map 값·
// struct 멤버·Optional<struct>·InstancedStruct 내용·PropertyBag 멤버·struct 정적 배열·ReadOnly)를
// 강한 참조와 함께 한 묶음으로 바꾸는 것, 기대 타입·기록할 수 없는 필드의 거부.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using reflection_fixture::PropertyBagHolder;
using reflection_fixture::WeakHolder;
using reflection_fixture::WeakLink;
using reflection_fixture::WeakMixedHolder;
using reflection_fixture::WeakNestHolder;
using reflection_fixture::WeakOther;
using reflection_fixture::WeakRestoreHolder;
using reflection_fixture::WeakTarget;

namespace weak_replace_reference_tests_file {

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 모듈 타입 등록과 만든 객체의 root다(소멸: 객체 → Registry → 등록).
struct Fixture {
    explicit Fixture(SystemAllocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registration(types, allocator_),
          registry(allocator_, types, {0x57524546, 1}), access(registry.OwnerAccess()),
          roots(allocator_) {
    }

    bool Start() noexcept {
        return static_cast<bool>(
            generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    // T를 만들어 root로 쥐고 handle을 돌려준다(실패면 null).
    template <class T>
    ObjectHandle Make() noexcept {
        auto made = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        if (!made) {
            return ObjectHandle{};
        }

        const ObjectHandle handle = made.Value().Handle();
        auto pinned = registry.TryPin<Object>(access, handle);
        if (!pinned || !roots.TryPushBack(Move(pinned.Value()))) {
            return ObjectHandle{};
        }

        return handle;
    }

    // owner(T)의 Borrow를 쥔 채 edit(object)를 부른다(강한 참조는 SetReference로, weak·값은 직접).
    template <class T, class F>
    ErrorCode Edit(ObjectHandle owner, F&& edit) noexcept {
        auto borrowed = registry.Resolve<T>(access, owner);
        if (!borrowed) {
            return borrowed.Error();
        }

        auto resolved = borrowed.Value().Get();
        if (!resolved) {
            return resolved.Error();
        }

        const Result<void> edited = edit(*resolved.Value());
        return edited ? ErrorCode::None : edited.Error();
    }

    // owner(T)의 지금 값이다(읽지 못하면 nullptr — 다음 Registry 호출 전까지 쓴다).
    template <class T>
    T* Read(ObjectHandle owner) noexcept {
        auto borrowed = registry.Resolve<T>(access, owner);
        if (!borrowed) {
            return nullptr;
        }

        auto resolved = borrowed.Value().Get();
        return resolved ? resolved.Value() : nullptr;
    }

    SystemAllocator& allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    ObjectAccessContext access;
    Array<RootRef<Object>> roots;
};

WeakLink LinkTo(ObjectHandle target, uint32 slot) noexcept {
    WeakLink link;
    link.target = WeakObjectRef<WeakTarget>(target);
    link.slot = slot;
    return link;
}

// 적용 통지(OnUndoApplied) 묶음 수와 쓴 대상 수를 센다.
class WeakUndoCounter final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch&) noexcept override {
    }

    void OnAfterEdit(const EditBatch&) noexcept override {
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    void OnUndoApplied(const EditBatch& batch) noexcept override {
        ++batches;
        for (const EditObjectResult& result : batch.results) {
            written += result.write == EditWriteState::Written ? 1 : 0;
        }
    }

    uint32 batches = 0;
    uint32 written = 0;
};

// holder를 old·other로 채운다: target·any·strong·link는 old, second는 other, targets [old, other,
// old], group.links [old, other].
ErrorCode FillHolder(Fixture& fixture, ObjectHandle holder, ObjectHandle old,
                     ObjectHandle other) noexcept {
    return fixture.Edit<WeakHolder>(holder, [&](WeakHolder& object) noexcept {
        object.target = WeakObjectRef<WeakTarget>(old);
        object.any = WeakObjectRef<>(old);
        object.link = LinkTo(old, 1);
        const ObjectHandle listed[] = {old, other, old};
        for (const ObjectHandle handle : listed) {
            if (!object.targets.TryPushBack(WeakObjectRef<WeakTarget>(handle))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (!object.group.links.TryPushBack(LinkTo(old, 2)) ||
            !object.group.links.TryPushBack(LinkTo(other, 3))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const Result<void> steps[] = {
            fixture.registry.SetReference(fixture.access, holder, object.strong, old),
            fixture.registry.SetReference(fixture.access, holder, object.second, other)};
        for (const Result<void>& step : steps) {
            if (!step) {
                return Result<void>::Failure(step.Error());
            }
        }

        return Result<void>::Success();
    });
}

// 묶음 서술 id의 상위 값이다(하위는 자리 번호).
constexpr uint64 WeakBagDescIdHigh = 0x57524250;

// 묶음 서술 하나를 descs 끝에 붙인다(이름 할당·push 실패는 거짓).
bool PushWeakBagDesc(Array<PropertyBagPropertyDesc>& descs, uint64 slot, StringView name,
                     PropertyBagPropertyType type, TypeId typeId,
                     PropertyBagContainerType container = PropertyBagContainerType::None,
                     PropertyBagPropertyType keyType = PropertyBagPropertyType::None) noexcept {
    PropertyBagPropertyDesc desc(descs.GetAllocator());
    desc.id = Guid{WeakBagDescIdHigh, slot};
    desc.valueType = type;
    desc.valueTypeId = typeId;
    desc.container = container;
    desc.keyType = keyType;
    return desc.name.TryAssign(name) && descs.TryPushBack(Move(desc));
}

// target을 가리키는 weak 값이다.
FieldValue WeakBagValue(Allocator& allocator, ObjectHandle target) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::WeakObjectReference;
    value.reference = target;
    return value;
}

// Int32 Map 키다.
FieldValue WeakBagKey(Allocator& allocator, int64 key) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = key;
    return value;
}

// 묶음 이름 자리의 weak 대상이다(읽지 못하면 null).
ObjectHandle WeakBagTarget(const PropertyBag& bag, StringView name, Allocator& allocator) noexcept {
    FieldValue out(allocator);
    return bag.GetValue(name, out) ? out.reference : ObjectHandle{};
}

} // namespace

// 살아 있는 객체 나열(c2c-D2): 만든 객체가 모두 슬롯 순서로 붙고(out 앞 내용은 그대로), 생성
// 트랜잭션이 열려 있으면 Busy·out 불변이다.
TEST(WeakReplace_CollectObjectsListsLiveInSlotOrder) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle made[] = {fixture.Make<WeakTarget>(), fixture.Make<WeakHolder>(),
                                 fixture.Make<WeakOther>()};
    for (const ObjectHandle handle : made) {
        REQUIRE(!handle.IsNull());
    }

    Array<ObjectHandle> objects(allocator);
    REQUIRE(objects.TryPushBack(ObjectHandle{}));
    REQUIRE(fixture.registry.CollectObjects(fixture.access, objects));
    REQUIRE(objects.Size() >= 4);
    CHECK(objects[0].IsNull());
    for (usize index = 2; index < objects.Size(); ++index) {
        CHECK(objects[index - 1].slot < objects[index].slot);
    }

    for (const ObjectHandle handle : made) {
        bool listed = false;
        for (const ObjectHandle object : objects) {
            listed = listed || object == handle;
        }

        CHECK(listed);
    }

    const usize before = objects.Size();
    {
        ConstructionContext open(fixture.registry, fixture.access);
        CHECK(ErrorOf(fixture.registry.CollectObjects(fixture.access, objects)) == ErrorCode::Busy);
        CHECK(objects.Size() == before);
    }
}

// 모든 weak 자리(c2c-D1): WeakHolder(최상위 기대 타입·Object, struct 멤버, 배열, struct 안 struct
// 배열)·WeakNestHolder(Optional<struct>, Map struct 값, InstancedStruct·그 배열, struct 정적
// 배열)·WeakRestoreHolder(ReadOnly·Notify weak, struct 배열)의 old가 fresh로 바뀌고 other는
// 그대로다. 강한 참조(strong)와 weak는 owner마다 한 대상이고 통지는 한 묶음이다.
TEST(WeakReplace_ReplacesEveryWeakPosition) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle old = fixture.Make<WeakTarget>();
    const ObjectHandle fresh = fixture.Make<WeakTarget>();
    const ObjectHandle other = fixture.Make<WeakTarget>();
    const ObjectHandle holder = fixture.Make<WeakHolder>();
    const ObjectHandle nest = fixture.Make<WeakNestHolder>();
    const ObjectHandle restore = fixture.Make<WeakRestoreHolder>();
    REQUIRE(!old.IsNull() && !fresh.IsNull() && !other.IsNull() && !holder.IsNull() &&
            !nest.IsNull() && !restore.IsNull());
    REQUIRE(FillHolder(fixture, holder, old, other) == ErrorCode::None);
    Allocator& objects = fixture.registry.ObjectAllocator();
    REQUIRE(fixture.Edit<WeakNestHolder>(nest, [&](WeakNestHolder& object) noexcept {
        object.maybe.Emplace(LinkTo(old, 1));
        String a(objects);
        String b(objects);
        if (!a.TryAssign("a") || !b.TryAssign("b") ||
            !object.byKey.Insert(Move(a), LinkTo(old, 2)) ||
            !object.byKey.Insert(Move(b), LinkTo(other, 3)) ||
            !object.boxed.Emplace<WeakLink>(fixture.types, objects) ||
            !object.boxes.TryEmplaceBack() ||
            !object.boxes[0].Emplace<WeakLink>(fixture.types, objects)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        *object.boxed.Get<WeakLink>() = LinkTo(old, 4);
        *object.boxes[0].Get<WeakLink>() = LinkTo(other, 5);
        object.pair[0] = LinkTo(old, 6);
        object.pair[1] = LinkTo(other, 7);
        return Result<void>::Success();
    }) == ErrorCode::None);
    REQUIRE(fixture.Edit<WeakRestoreHolder>(restore, [&](WeakRestoreHolder& object) noexcept {
        object.locked = WeakObjectRef<WeakTarget>(old);
        object.watched = WeakObjectRef<WeakTarget>(old);
        return object.links.TryPushBack(LinkTo(old, 8))
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    }) == ErrorCode::None);

    EditObservers observers(allocator);
    WeakUndoCounter counter;
    REQUIRE(observers.Add(counter));
    fixture.registry.SetEditObservers(&observers);
    const ObjectReplacement pairs[] = {{old, fresh}};
    ReferenceReplaceOutcome outcome;
    REQUIRE(ReplaceReferences(fixture.registry, fixture.access, pairs, nullptr, nullptr, outcome));
    // holder: target·any·link·targets 둘·group 하나 = 6, nest: maybe·byKey a·boxed·pair[0] = 4,
    // restore: locked·watched·links = 3 — weak 13, 강한 strong 1.
    CHECK(outcome.owners == 3);
    CHECK(outcome.weakHandles == 13 && outcome.handles == 14);
    // holder 필드 strong·target·any·link·targets·group, nest maybe·byKey·boxed·pair, restore
    // locked·watched·links.
    CHECK(outcome.fields == 13);
    CHECK(outcome.externalFields == 0 && outcome.unreverted == 0);
    CHECK(counter.batches == 1 && counter.written == 3);
    fixture.registry.SetEditObservers(nullptr);

    WeakHolder* held = fixture.Read<WeakHolder>(holder);
    REQUIRE(held != nullptr);
    CHECK(held->target.Handle() == fresh && held->any.Handle() == fresh);
    CHECK(held->strong.Handle() == fresh && held->second.Handle() == other);
    CHECK(held->link.target.Handle() == fresh && held->link.slot == 1);
    REQUIRE(held->targets.Size() == 3);
    CHECK(held->targets[0].Handle() == fresh && held->targets[1].Handle() == other &&
          held->targets[2].Handle() == fresh);
    REQUIRE(held->group.links.Size() == 2);
    CHECK(held->group.links[0].target.Handle() == fresh && held->group.links[0].slot == 2);
    CHECK(held->group.links[1].target.Handle() == other);

    WeakNestHolder* nested = fixture.Read<WeakNestHolder>(nest);
    REQUIRE(nested != nullptr);
    REQUIRE(nested->maybe.HasValue());
    CHECK(nested->maybe.Value().target.Handle() == fresh);
    const WeakLink* a = nested->byKey.Find(StringView("a"));
    const WeakLink* b = nested->byKey.Find(StringView("b"));
    REQUIRE(a != nullptr && b != nullptr);
    CHECK(a->target.Handle() == fresh && a->slot == 2 && b->target.Handle() == other);
    REQUIRE(nested->boxed.Get<WeakLink>() != nullptr && nested->boxes.Size() == 1 &&
            nested->boxes[0].Get<WeakLink>() != nullptr);
    CHECK(nested->boxed.Get<WeakLink>()->target.Handle() == fresh);
    CHECK(nested->boxes[0].Get<WeakLink>()->target.Handle() == other);
    CHECK(nested->pair[0].target.Handle() == fresh && nested->pair[1].target.Handle() == other);

    WeakRestoreHolder* restored = fixture.Read<WeakRestoreHolder>(restore);
    REQUIRE(restored != nullptr);
    CHECK(restored->locked.Handle() == fresh && restored->watched.Handle() == fresh);
    REQUIRE(restored->links.Size() == 1);
    CHECK(restored->links[0].target.Handle() == fresh);

    // 다시 부르면 바꿀 것이 없다.
    REQUIRE(ReplaceReferences(fixture.registry, fixture.access, pairs, nullptr, nullptr, outcome));
    CHECK(outcome.owners == 0 && outcome.handles == 0 && outcome.weakHandles == 0);
}

// PropertyBag 자리(리플렉션 B9n4a — Docs/Design/ReflectionExtensions.ko.md 28.6절): 필드 묶음의
// Object 멤버·Object 배열·weak struct 멤버·Object Map 값과 묶음 배열 원소 안의 Object 멤버가
// 바뀌고 other는 그대로다. 필드 둘(value·list)이 한 owner에 묶인다.
TEST(WeakReplace_ReplacesPropertyBagMembers) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle old = fixture.Make<WeakTarget>();
    const ObjectHandle fresh = fixture.Make<WeakTarget>();
    const ObjectHandle other = fixture.Make<WeakTarget>();
    const ObjectHandle holder = fixture.Make<PropertyBagHolder>();
    REQUIRE(!old.IsNull() && !fresh.IsNull() && !other.IsNull() && !holder.IsNull());
    using Type = PropertyBagPropertyType;
    using Container = PropertyBagContainerType;
    const TypeId target = TypeIdOf<WeakTarget>();
    Array<PropertyBagPropertyDesc> descs(allocator);
    REQUIRE(PushWeakBagDesc(descs, 1, "Target", Type::Object, target) &&
            PushWeakBagDesc(descs, 2, "Targets", Type::Object, target, Container::Array) &&
            PushWeakBagDesc(descs, 3, "Link", Type::Struct, TypeIdOf<WeakLink>()) &&
            PushWeakBagDesc(descs, 4, "Lookup", Type::Object, target, Container::Map, Type::Int32));
    Array<PropertyBagPropertyDesc> single(allocator);
    REQUIRE(PushWeakBagDesc(single, 1, "Target", Type::Object, target));
    Allocator& objects = fixture.registry.ObjectAllocator();
    REQUIRE(fixture.Edit<PropertyBagHolder>(holder, [&](PropertyBagHolder& object) noexcept {
        PropertyBag& bag = object.value;
        if (auto described = bag.AddProperties(fixture.types, objects, descs.View()); !described) {
            return described;
        }

        if (auto set = bag.SetValue("Target", WeakBagValue(allocator, old)); !set) {
            return set;
        }

        auto targets = bag.GetMutableArray("Targets");
        if (!targets) {
            return Result<void>::Failure(targets.Error());
        }

        const ObjectHandle listed[] = {old, other, old};
        for (const ObjectHandle handle : listed) {
            if (auto added = targets.Value().AddValue(WeakBagValue(allocator, handle)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        const WeakLink link = LinkTo(old, 4);
        if (auto set = bag.SetStruct("Link", TypeIdOf<WeakLink>(), &link); !set) {
            return set;
        }

        auto lookup = bag.GetMutableMap("Lookup");
        if (!lookup) {
            return Result<void>::Failure(lookup.Error());
        }

        if (auto set = lookup.Value().Set(WeakBagKey(allocator, 1), WeakBagValue(allocator, old));
            !set) {
            return set;
        }

        if (auto set = lookup.Value().Set(WeakBagKey(allocator, 2), WeakBagValue(allocator, other));
            !set) {
            return set;
        }

        if (!object.list.TryEmplaceBack()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto described = object.list[0].AddProperties(fixture.types, objects, single.View());
            !described) {
            return described;
        }

        return object.list[0].SetValue("Target", WeakBagValue(allocator, old));
    }) == ErrorCode::None);

    const ObjectReplacement pairs[] = {{old, fresh}};
    ReferenceReplaceOutcome outcome;
    REQUIRE(ReplaceReferences(fixture.registry, fixture.access, pairs, nullptr, nullptr, outcome));
    // value: Target·Targets 둘·Link·Lookup 1 = 5, list[0] Target 1 — weak 6, 필드 value·list.
    CHECK(outcome.owners == 1);
    CHECK(outcome.weakHandles == 6 && outcome.handles == 6);
    CHECK(outcome.fields == 2);
    CHECK(outcome.externalFields == 0 && outcome.unreverted == 0);

    PropertyBagHolder* held = fixture.Read<PropertyBagHolder>(holder);
    REQUIRE(held != nullptr);
    const PropertyBag& bag = held->value;
    CHECK(WeakBagTarget(bag, "Target", allocator) == fresh);
    auto targets = bag.GetArray("Targets");
    REQUIRE(targets && targets.Value().Num() == 3);
    const ObjectHandle expected[] = {fresh, other, fresh};
    for (usize index = 0; index < 3; ++index) {
        FieldValue element(allocator);
        REQUIRE(targets.Value().GetValue(index, element));
        CHECK(element.reference == expected[index]);
    }

    auto link = bag.GetStruct("Link", TypeIdOf<WeakLink>());
    REQUIRE(link);
    const WeakLink* linked = static_cast<const WeakLink*>(link.Value());
    CHECK(linked->target.Handle() == fresh && linked->slot == 4);
    auto lookup = bag.GetMap("Lookup");
    REQUIRE(lookup);
    FieldValue first(allocator);
    FieldValue second(allocator);
    REQUIRE(lookup.Value().Find(WeakBagKey(allocator, 1), first));
    REQUIRE(lookup.Value().Find(WeakBagKey(allocator, 2), second));
    CHECK(first.reference == fresh && second.reference == other);
    REQUIRE(held->list.Size() == 1);
    CHECK(WeakBagTarget(held->list[0], "Target", allocator) == fresh);

    // 다시 부르면 바꿀 것이 없다.
    REQUIRE(ReplaceReferences(fixture.registry, fixture.access, pairs, nullptr, nullptr, outcome));
    CHECK(outcome.owners == 0 && outcome.weakHandles == 0);
}

// 기대 타입(c2c-D3): WeakTarget 자리에 WeakOther는 TypeMismatch이고 아무것도 쓰지 않는다(같은
// owner의 강한 참조와 Object 기대 weak(any)도 그대로). from 집합 owner의 weak는 두고, filter가 거른
// 필드도 둔다.
TEST(WeakReplace_TypeMismatchFilterAndDoomedOwner) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle old = fixture.Make<WeakTarget>();
    const ObjectHandle stranger = fixture.Make<WeakOther>();
    const ObjectHandle other = fixture.Make<WeakTarget>();
    const ObjectHandle holder = fixture.Make<WeakHolder>();
    REQUIRE(!old.IsNull() && !stranger.IsNull() && !other.IsNull() && !holder.IsNull());
    REQUIRE(FillHolder(fixture, holder, old, other) == ErrorCode::None);

    // WeakOther는 strong(ObjectRef<WeakTarget>)에도 맞지 않지만 weak 검사가 먼저 실패한다.
    const ObjectReplacement mismatch[] = {{old, stranger}};
    ReferenceReplaceOutcome outcome;
    CHECK(ErrorOf(ReplaceReferences(fixture.registry, fixture.access, mismatch, nullptr, nullptr,
                                    outcome)) == ErrorCode::TypeMismatch);
    CHECK(outcome.owners == 0 && outcome.unreverted == 0);
    WeakHolder* held = fixture.Read<WeakHolder>(holder);
    REQUIRE(held != nullptr);
    CHECK(held->target.Handle() == old && held->any.Handle() == old &&
          held->strong.Handle() == old && held->link.target.Handle() == old);

    // holder 자신이 from이면(곧 사라진다) 그 안의 weak는 두고, 다른 holder가 그것을 가리키면
    // 바꾼다. filter는 link 필드를 거른다.
    const ObjectHandle doomed = holder;
    const ObjectHandle successor = fixture.Make<WeakHolder>();
    const ObjectHandle watcher = fixture.Make<WeakHolder>();
    REQUIRE(!successor.IsNull() && !watcher.IsNull());
    REQUIRE(fixture.Edit<WeakHolder>(watcher, [&](WeakHolder& object) noexcept {
        object.target = WeakObjectRef<WeakTarget>(doomed);
        object.link = LinkTo(doomed, 9);
        return Result<void>::Success();
    }) == ErrorCode::None);

    struct Skip {
        Guid field;
    };
    Skip skip{};
    for (const FieldSchema& field : GeneratedType<WeakHolder>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView("link")) {
            skip.field = field.id;
        }
    }

    REQUIRE(!(skip.field == Guid{}));
    const ReferenceFieldFilter filter = [](void* user, ObjectHandle, Guid field) noexcept {
        return !(field == static_cast<const Skip*>(user)->field);
    };
    const ObjectReplacement pairs[] = {{old, other}, {doomed, successor}};
    REQUIRE(ReplaceReferences(fixture.registry, fixture.access, pairs, filter, &skip, outcome));
    CHECK(outcome.owners == 1 && outcome.weakHandles == 1);
    held = fixture.Read<WeakHolder>(doomed);
    REQUIRE(held != nullptr);
    CHECK(held->target.Handle() == old && held->strong.Handle() == old);
    WeakHolder* watching = fixture.Read<WeakHolder>(watcher);
    REQUIRE(watching != nullptr);
    CHECK(watching->target.Handle() == successor && watching->link.target.Handle() == doomed);
}

// 기록할 수 없는 필드(c2c-D4): 강한 참조와 weak를 함께 담은 struct의 weak가 from을 가리키면
// Unsupported이고 아무것도 쓰지 않는다(같은 호출의 다른 owner도). from을 가리키지 않으면 지나간다.
TEST(WeakReplace_MixedStructFieldIsUnsupported) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle old = fixture.Make<WeakTarget>();
    const ObjectHandle fresh = fixture.Make<WeakTarget>();
    const ObjectHandle other = fixture.Make<WeakTarget>();
    const ObjectHandle mixed = fixture.Make<WeakMixedHolder>();
    const ObjectHandle holder = fixture.Make<WeakHolder>();
    REQUIRE(!old.IsNull() && !fresh.IsNull() && !other.IsNull() && !mixed.IsNull() &&
            !holder.IsNull());
    REQUIRE(FillHolder(fixture, holder, old, other) == ErrorCode::None);
    REQUIRE(fixture.Edit<WeakMixedHolder>(mixed, [&](WeakMixedHolder& object) noexcept {
        object.mixed.watch = WeakObjectRef<WeakTarget>(old);
        return fixture.registry.SetReference(fixture.access, mixed, object.mixed.keep, other);
    }) == ErrorCode::None);

    const ObjectReplacement pairs[] = {{old, fresh}};
    ReferenceReplaceOutcome outcome;
    CHECK(ErrorOf(ReplaceReferences(fixture.registry, fixture.access, pairs, nullptr, nullptr,
                                    outcome)) == ErrorCode::Unsupported);
    CHECK(outcome.owners == 0);
    WeakMixedHolder* held = fixture.Read<WeakMixedHolder>(mixed);
    REQUIRE(held != nullptr);
    CHECK(held->mixed.watch.Handle() == old && held->mixed.keep.Handle() == other);
    WeakHolder* plain = fixture.Read<WeakHolder>(holder);
    REQUIRE(plain != nullptr);
    CHECK(plain->target.Handle() == old && plain->strong.Handle() == old);

    // mixed가 from을 가리키지 않으면 holder만 바뀐다.
    REQUIRE(fixture.Edit<WeakMixedHolder>(mixed, [&](WeakMixedHolder& object) noexcept {
        object.mixed.watch = WeakObjectRef<WeakTarget>(other);
        return Result<void>::Success();
    }) == ErrorCode::None);
    REQUIRE(ReplaceReferences(fixture.registry, fixture.access, pairs, nullptr, nullptr, outcome));
    CHECK(outcome.owners == 1 && outcome.weakHandles == 6);
    plain = fixture.Read<WeakHolder>(holder);
    REQUIRE(plain != nullptr);
    CHECK(plain->target.Handle() == fresh && plain->strong.Handle() == fresh);
}

} // namespace weak_replace_reference_tests_file

#endif
