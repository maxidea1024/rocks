#include <ReflectionTestFixtures/NotifyFixture.generated.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditObjects.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 쓴 값을 보고 거부하는 문지기(EditGuard::AcceptsResult) 시험이다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.17절 E8): 거부한 객체만 쓰기 전 값으로 돌아가고, 강한 참조와 weak
// 참조와 끌기가 같으며, 전파에는 묻지 않는다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using reflection_fixture::NotifyHolder;
using reflection_fixture::NotifyKind;
using reflection_fixture::NotifyModel;
using reflection_fixture::NotifyPoint;
using reflection_fixture::NotifySlot;

namespace edit_guard_result_tests_file {

namespace {

ObjectHandle ReadReference(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle object, PropertyPath path) noexcept {
    FieldValue value(registry.ObjectAllocator());
    return PathRead(registry, access, object, path, value) ? value.reference : ObjectHandle{};
}

// path가 outside를 가리키게 된 쓰기를 받지 않는다.
class OutsideGuard final : public EditGuard {
public:
    OutsideGuard(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept
        : registry_(registry), access_(access) {
    }

    bool AllowsEdit(ObjectHandle, const EditQuery& query) const noexcept override {
        lastKind = query.kind;
        return true;
    }

    bool ChecksResult(ObjectHandle, Span<const EditItem>) const noexcept override {
        return checks;
    }

    bool AcceptsResult(ObjectHandle object, Span<const EditItem> items) const noexcept override {
        ++asked;
        for (const EditItem& item : items) {
            if (ReadReference(registry_, access_, object, item.path) == outside) {
                return false;
            }
        }

        return true;
    }

    ObjectHandle outside{};
    bool checks = true;
    mutable uint32 asked = 0;
    mutable EditChangeKind lastKind = EditChangeKind::General;

private:
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
};

// 마지막 편집의 객체별 결과를 적는다.
class ResultRecorder final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch&) noexcept override {
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        count = 0;
        for (const EditObjectResult& result : batch.results) {
            if (count < 2) {
                results[count++] = result;
            }
        }
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    EditObjectResult results[2];
    usize count = 0;
};

struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : types(allocator), registry(allocator, types, {0x47525354, 1}),
          access(registry.OwnerAccess()), observers(allocator), guard(registry, access) {
    }

    bool Start() noexcept {
        if (!GeneratedType<NotifyModel>::Register(types) ||
            !GeneratedType<NotifyKind>::Register(types) ||
            !GeneratedType<NotifyPoint>::Register(types) ||
            !GeneratedType<NotifySlot>::Register(types) ||
            !GeneratedType<NotifyHolder>::Register(types) || !observers.Add(recorder)) {
            return false;
        }

        registry.SetEditObservers(&observers);
        observers.SetGuard(&guard);
        auto holder = types.Acquire(TypeIdOf<NotifyHolder>());
        auto model = types.Acquire(TypeIdOf<NotifyModel>());
        return holder && model &&
               ParsePropertyPath(holder.Value(), StringView("target"), strong).IsOk() &&
               ParsePropertyPath(model.Value(), StringView("partner"), weak).IsOk();
    }

    bool Finish() noexcept {
        observers.SetGuard(nullptr);
        registry.SetEditObservers(nullptr);
        return registry.Shutdown(access).IsOk();
    }

    TypeRegistry types;
    ObjectRegistry registry;
    const ObjectAccessContext access;
    EditObservers observers;
    OutsideGuard guard;
    ResultRecorder recorder;
    PropertyPathBuffer strong;
    PropertyPathBuffer weak;
};

// 객체마다 targets의 대상을 쓴다.
struct ReferenceWrite {
    Scene& scene;
    PropertyPath path;
    ValueKind kind;
    Span<const ObjectHandle> targets;
};

EditWrite WriteReference(void* user, ObjectHandle object, uint32 index) noexcept {
    auto& write = *static_cast<ReferenceWrite*>(user);
    FieldValue value(write.scene.registry.ObjectAllocator());
    value.kind = write.kind;
    value.reference = write.targets[index];
    auto written = PathWrite(write.scene.registry, write.scene.access, object, write.path, value);
    return written ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                   : EditWrite{EditWriteState::NotWritten, false, written.Error()};
}

} // namespace

// 여러 객체를 함께 쓰면 거부한 객체만 돌아간다.
TEST(EditGuardResult_RestoresOnlyTheRefusedObject) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Start());
    {
        ObjectRegistry& registry = scene.registry;
        const ObjectAccessContext& access = scene.access;
        auto inside = registry.NewObject<NotifyModel>(access, TypeIdOf<NotifyModel>(), {}, {});
        auto outside = registry.NewObject<NotifyModel>(access, TypeIdOf<NotifyModel>(), {}, {});
        auto first = registry.NewObject<NotifyHolder>(access, TypeIdOf<NotifyHolder>(), {}, {});
        auto second = registry.NewObject<NotifyHolder>(access, TypeIdOf<NotifyHolder>(), {}, {});
        REQUIRE(inside && outside && first && second);
        scene.guard.outside = outside.Value().Handle();
        const ObjectHandle objects[] = {first.Value().Handle(), second.Value().Handle()};
        const EditItem items[] = {{scene.strong.View(), EditChangeKind::ResetToDefault}};
        const ObjectHandle start[] = {inside.Value().Handle(), inside.Value().Handle()};
        ReferenceWrite write{scene, scene.strong.View(), ValueKind::ObjectReference, start};
        REQUIRE(EditObjects(registry, access, {objects, items, EditOrigin::User}, &WriteReference,
                            &write));
        CHECK(scene.guard.lastKind == EditChangeKind::ResetToDefault);

        const ObjectHandle mixed[] = {outside.Value().Handle(), ObjectHandle{}};
        write.targets = mixed;
        auto edited = EditObjects(registry, access, {objects, items, EditOrigin::Tool},
                                  &WriteReference, &write);
        REQUIRE(edited);
        CHECK(edited.Value().written == 1 && edited.Value().failed == 1);
        CHECK(edited.Value().firstError == ErrorCode::Unsupported);
        CHECK(ReadReference(registry, access, objects[0], scene.strong.View()) == start[0]);
        CHECK(ReadReference(registry, access, objects[1], scene.strong.View()).IsNull());
        REQUIRE(scene.recorder.count == 2);
        CHECK(scene.recorder.results[0].write == EditWriteState::NotWritten);
        CHECK(!scene.recorder.results[0].changed);
        CHECK(scene.recorder.results[0].result == ErrorCode::Unsupported);
        CHECK(scene.recorder.results[1].write == EditWriteState::Written);

        // 결과를 보지 않겠다는 문지기와 전파에는 묻지 않는다.
        const uint32 asked = scene.guard.asked;
        write.targets = Span<const ObjectHandle>(mixed, 1);
        const Span<const ObjectHandle> one(objects, 1);
        REQUIRE(EditObjects(registry, access, {one, items, EditOrigin::Propagation},
                            &WriteReference, &write));
        CHECK(ReadReference(registry, access, objects[0], scene.strong.View()) == mixed[0]);
        scene.guard.checks = false;
        REQUIRE(
            EditObjects(registry, access, {one, items, EditOrigin::User}, &WriteReference, &write));
        CHECK(scene.guard.asked == asked);
    }

    CHECK(scene.Finish());
}

// weak 참조도 같다.
TEST(EditGuardResult_RestoresWeakReference) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Start());
    {
        ObjectRegistry& registry = scene.registry;
        const ObjectAccessContext& access = scene.access;
        auto inside = registry.NewObject<NotifyModel>(access, TypeIdOf<NotifyModel>(), {}, {});
        auto outside = registry.NewObject<NotifyModel>(access, TypeIdOf<NotifyModel>(), {}, {});
        auto owner = registry.NewObject<NotifyModel>(access, TypeIdOf<NotifyModel>(), {}, {});
        REQUIRE(inside && outside && owner);
        scene.guard.outside = outside.Value().Handle();
        const ObjectHandle objects[] = {owner.Value().Handle()};
        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = inside.Value().Handle();
        auto accepted = EditField(registry, access, objects, scene.weak.View(), value,
                                  EditChangeKind::Committed, EditOrigin::User);
        REQUIRE(accepted);
        CHECK(accepted.Value().written == 1);
        value.reference = outside.Value().Handle();
        auto refused = EditField(registry, access, objects, scene.weak.View(), value,
                                 EditChangeKind::Committed, EditOrigin::User);
        REQUIRE(refused);
        CHECK(refused.Value().failed == 1);
        CHECK(refused.Value().firstError == ErrorCode::Unsupported);
        CHECK(ReadReference(registry, access, objects[0], scene.weak.View()) ==
              inside.Value().Handle());
    }

    CHECK(scene.Finish());
}

// 끄는 동안 거부한 갱신은 앞 갱신의 값으로, 취소는 시작 값으로 돌아간다.
TEST(EditGuardResult_InteractiveKeepsTheLastAcceptedValue) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Start());
    {
        ObjectRegistry& registry = scene.registry;
        const ObjectAccessContext& access = scene.access;
        auto inside = registry.NewObject<NotifyModel>(access, TypeIdOf<NotifyModel>(), {}, {});
        auto outside = registry.NewObject<NotifyModel>(access, TypeIdOf<NotifyModel>(), {}, {});
        auto owner = registry.NewObject<NotifyHolder>(access, TypeIdOf<NotifyHolder>(), {}, {});
        REQUIRE(inside && outside && owner);
        scene.guard.outside = outside.Value().Handle();
        const ObjectHandle objects[] = {owner.Value().Handle()};
        const EditItem items[] = {{scene.strong.View(), EditChangeKind::Committed}};
        auto begun = InteractiveEdit::Begin(registry, access, {objects, items, EditOrigin::User});
        REQUIRE(begun);
        const ObjectHandle good[] = {inside.Value().Handle()};
        const ObjectHandle bad[] = {outside.Value().Handle()};
        ReferenceWrite write{scene, scene.strong.View(), ValueKind::ObjectReference, good};
        auto updated = begun.Value().Update(&WriteReference, &write);
        REQUIRE(updated);
        CHECK(updated.Value().written == 1);
        write.targets = bad;
        updated = begun.Value().Update(&WriteReference, &write);
        REQUIRE(updated);
        CHECK(updated.Value().failed == 1);
        CHECK(ReadReference(registry, access, objects[0], scene.strong.View()) == good[0]);
        REQUIRE(begun.Value().Cancel());
        CHECK(ReadReference(registry, access, objects[0], scene.strong.View()).IsNull());
    }

    CHECK(scene.Finish());
}

} // namespace edit_guard_result_tests_file

#endif
