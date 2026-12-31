#pragma once

// 컴포넌트 필드 편집 시험의 공용 틀이다(Docs/Design/EngineRuntime 24.2.9·24.3.10절). 사용자 편집
// 경로(EditField)로 값을 쓰고, 편집이 알린 필드로 undo한다.
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Object/EditCondition.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <stdio.h>

#if ROCKS_WITH_EDITOR_DATA
namespace component_edit_test_support {

using namespace rocks;

constexpr usize MaxUndoFields = 4;

// 편집할 컴포넌트 하나다. 가리키는 값은 시험이 소유한다.
//
// 사용 예:
//   ComponentEditTarget target{&world, &types, &allocator, box, GeneratedType<BoxComponent>::Id()};
//   REQUIRE(target.Edit("boundsScale", 2.0f));
struct ComponentEditTarget {
    template <class T, class Read>
    auto Of(Read&& read) noexcept {
        auto value = world->With<T>(component, [&](T& object) noexcept { return read(object); });
        return value ? value.Value() : decltype(read(*static_cast<T*>(nullptr))){};
    }

    bool PathOf(StringView field, PropertyPathBuffer& out) noexcept {
        auto lease = types->Acquire(type);
        return lease && ParsePropertyPath(lease.Value(), field, out).IsOk();
    }

    // 사용자가 field를 value로 바꾼다. 쓰지 않았으면(같은 값) 거짓이다.
    bool Edit(StringView field, const FieldValue& value) noexcept {
        PropertyPathBuffer path;
        if (!PathOf(field, path)) {
            return false;
        }

        const ObjectHandle targets[] = {component};
        auto edited = EditField(world->Objects(), world->Access(), targets, path.View(), value,
                                EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1 && edited.Value().failed == 0;
    }

    bool Edit(StringView field, float number) noexcept {
        FieldValue value(*allocator);
        value.kind = ValueKind::Float32;
        value.float32 = number;
        return Edit(field, value);
    }

    bool Edit(StringView field, double number) noexcept {
        FieldValue value(*allocator);
        value.kind = ValueKind::Float64;
        value.float64 = number;
        return Edit(field, value);
    }

    bool Edit(StringView field, int32 number) noexcept {
        FieldValue value(*allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        return Edit(field, value);
    }

    bool Edit(StringView field, uint32 number) noexcept {
        FieldValue value(*allocator);
        value.kind = ValueKind::UInt32;
        value.unsignedInteger = number;
        return Edit(field, value);
    }

    bool Edit(StringView field, bool on) noexcept {
        FieldValue value(*allocator);
        value.kind = ValueKind::Bool;
        value.boolean = on;
        return Edit(field, value);
    }

    // enum 필드다.
    template <class E>
    bool EditEnum(StringView field, E choice) noexcept {
        FieldValue value(*allocator);
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<E>::Id();
        value.signedInteger = static_cast<int64>(choice);
        return Edit(field, value);
    }

    bool EditText(StringView field, StringView text) noexcept {
        FieldValue value(*allocator);
        value.kind = ValueKind::Utf8String;
        return value.string.TryAssign(text).IsOk() && Edit(field, value);
    }

    // soft 참조 필드다(경로 없는 대표 에셋).
    bool EditAsset(StringView field, AssetId asset) noexcept {
        FieldValue value(*allocator);
        value.kind = ValueKind::SoftObjectReference;
        value.guid = asset.value;
        return Edit(field, value);
    }

    // 사용자가 field를 편집할 수 있는지다. 타입의 CanEdit과 경로 마디마다의 EnableIf를 본다(편집
    // 명령의 검증과 같다).
    bool CanEdit(StringView field) noexcept {
        PropertyPathBuffer path;
        if (!PathOf(field, path)) {
            return false;
        }

        const ObjectHandle targets[] = {component};
        const ObjectAccessContext access = world->Access();
        auto refused = CanEditTargets(world->Objects(), access, targets, path.View());
        PathFieldChain chain;
        if (!refused || refused.Value() != NoTargetIndex ||
            !ResolvePathFields(world->Objects(), access, PathTarget(component), path.View(),
                               chain)) {
            return false;
        }

        for (usize step = 0; step < chain.count; ++step) {
            const FieldEditorMeta* const meta = chain.fields[step]->editor;
            if (meta == nullptr || meta->enableIf.ops.IsEmpty()) {
                continue;
            }

            const PropertyPath prefix{Span<const PathStep>(path.View().steps.Data(), step),
                                      path.View().keys};
            const EditConditionOwner owners[] = {{PathTarget(component), prefix}};
            const EditConditionTarget condition{&world->Objects(),
                                                &access,
                                                &world->Objects().Types(),
                                                allocator,
                                                owners,
                                                chain.owners[step],
                                                chain.fields[step]->id};
            auto enabled = EvaluateEditCondition(condition, meta->enableIf);
            if (enabled && enabled.Value() == EditConditionResult::False) {
                return false;
            }
        }

        return true;
    }

    World* world = nullptr;
    TypeRegistry* types = nullptr;
    Allocator* allocator = nullptr;
    ObjectHandle component;
    TypeId type{};
};

// 편집이 바꾼다고 알린 필드(항목과 동반 필드)의 전 값을 두었다가 되돌린다.
class EditRecorder final : public EditObserver {
public:
    explicit EditRecorder(ComponentEditTarget& target) noexcept
        : target_(target), observers_(*target.allocator) {
        ready = observers_.Add(*this).IsOk();
        target_.world->Objects().SetEditObservers(&observers_);
    }

    ~EditRecorder() {
        target_.world->Objects().SetEditObservers(nullptr);
    }

    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        count = 0;
        Record(batch.items[0].path.steps[0].fieldId);
        for (const EditCompanion& companion : batch.companions) {
            Record(companion.field);
        }
    }

    void OnAfterEdit(const EditBatch&) noexcept override {
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    bool Undo() noexcept {
        DetachedValue* boxes[MaxUndoFields] = {};
        for (usize index = 0; index < count; ++index) {
            boxes[index] = values_[index].Get();
        }

        const UndoTarget targets[] = {{target_.component, Span<const Guid>(fields_, count),
                                       Span<DetachedValue* const>(boxes, count)}};
        return ApplyUndo(target_.world->Objects(), target_.world->Access(),
                         Span<const UndoTarget>(targets, 1))
            .IsOk();
    }

    bool ready = false;
    usize count = 0;

private:
    void Record(Guid field) noexcept {
        auto box = UniquePtr<DetachedValue>::TryMake(*target_.allocator,
                                                     target_.world->Objects().ObjectAllocator());
        ready = ready && count < MaxUndoFields && box &&
                CaptureUndoValue(target_.world->Objects(), target_.world->Access(),
                                 target_.component, field, *box.Value())
                    .IsOk();
        if (!ready) {
            return;
        }

        fields_[count] = field;
        values_[count] = Move(box.Value());
        ++count;
    }

    ComponentEditTarget& target_;
    EditObservers observers_;
    Guid fields_[MaxUndoFields];
    UniquePtr<DetachedValue> values_[MaxUndoFields];
};

// watched 필드의 다음 통지 안에서 edit을 한 번 부른다. 실행 중 API가 낸 통지 안의 편집을 만든다.
//
// 사용 예:
//   NotifiedEdit nested(target, "initialLooping",
//                       [&]() noexcept { return target.Edit("initialPosition", 0.5f); });
//   ... 실행 중 API 호출 ...
//   CHECK(nested.Edited());
template <class EditCall>
class NotifiedEdit final {
public:
    NotifiedEdit(ComponentEditTarget& target, StringView watched, EditCall edit) noexcept
        : target_(target), edit_(Move(edit)) {
        PropertyPathBuffer path;
        if (!target.PathOf(watched, path)) {
            return;
        }

        auto subscribed = target.world->Objects().TrySubscribe(
            target.world->Access(), target.component, NotifyTarget{path.View().steps[0].fieldId},
            FieldChangeDelegate::CreateLambda([this](ObjectHandle, Guid) noexcept {
                if (!called_) {
                    called_ = true;
                    edited_ = edit_();
                }
            }));
        if (subscribed) {
            handle_ = subscribed.Value();
        }
    }

    ~NotifiedEdit() {
        (void)target_.world->Objects().Unsubscribe(target_.world->Access(), handle_);
    }

    NotifiedEdit(const NotifiedEdit&) = delete;
    NotifiedEdit& operator=(const NotifiedEdit&) = delete;

    bool Edited() const noexcept {
        return edited_;
    }

private:
    ComponentEditTarget& target_;
    EditCall edit_;
    FieldNotifyHandle handle_{};
    bool called_ = false;
    bool edited_ = false;
};

// 필드 선언 이름이 names에 있는지다.
inline bool Contains(Span<const char* const> names, StringView field) noexcept {
    for (const char* const name : names) {
        if (field == StringView(name)) {
            return true;
        }
    }

    return false;
}

// T의 편집 필드 가운데 setter, 통지, Apply가 없는 것의 수다(편집 필드가 없으면 1). 이름을 시험
// 출력에 남긴다. EditorOnly 필드는 통지와 Apply를 갖지 않는다(RMC2901). withoutApply는 쓸 때 읽어
// Apply가 없는 필드의 이름이다(통지는 있어야 한다).
template <class T>
uint32 BrokenEditFields(ComponentEditTarget& target,
                        Span<const char* const> withoutApply = {}) noexcept {
    auto type = target.types->Acquire(GeneratedType<T>::Id());
    auto scene = target.types->Acquire(GeneratedType<SceneComponent>::Id());
    if (!type || !scene) {
        test::RecordFailure("component type is not registered", __FILE__, __LINE__);
        return 1;
    }

    uint32 edited = 0;
    uint32 broken = 0;
    const Span<const FieldSchema> fields = type.Value().Schema().fields;
    for (usize index = 0; index < fields.Size(); ++index) {
        const FieldSchema& field = fields[index];
        const bool editable =
            field.editor != nullptr && field.editor->exposure == EditExposure::Edit;
        // SceneComponent의 필드는 이 시험의 몫이 아니다(mobility는 구조 명령이다 — WE-D9).
        if (!editable || scene.Value().FieldIndex(field.id) != TypeLease::NoField) {
            continue;
        }

        ++edited;
        const RuntimeFieldOps* const ops = type.Value().FieldOps(index);
        const bool updates =
            ops != nullptr &&
            (HasFlag(field.flags, FieldFlags::EditorOnly) ||
             (HasFlag(field.flags, FieldFlags::Notify) &&
              (ops->apply != nullptr ||
               Contains(withoutApply, StringView(field.name.Data(), field.name.Size())))));
        if (ops == nullptr || ops->setter == nullptr || !updates) {
            ++broken;
            // 스키마의 이름은 0으로 끝나지 않는다.
            char name[128];
            (void)snprintf(name, sizeof(name), "%.*s", static_cast<int>(field.name.Size()),
                           field.name.Data());
            test::RecordFailure(name, __FILE__, __LINE__);
        }
    }

    if (edited == 0) {
        test::RecordFailure("component type has no edit fields", __FILE__, __LINE__);
        return 1;
    }

    return broken;
}

// 편집한 값이 범위 안의 값으로 끝나는지다.
template <class T, class Value, class Read>
bool Settles(ComponentEditTarget& target, StringView field, Value given, Value expected,
             Read&& read) noexcept {
    return target.Edit(field, given) && target.Of<T>(read) == expected;
}

} // namespace component_edit_test_support
#endif
