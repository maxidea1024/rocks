#include "InspectorLog.h"
#include "InspectorSource.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/EditorDisplayText.h>

// 원본의 객체 필드 묶음 몫이다(Docs/Design/RocksStrata 47.5.1절 CT2 — UE가 컴포넌트 필드 안으로
// 들어가 그 속성을 Actor의 Details에 넣는 것): 배치가 기록한 묶음을 대상 묶음으로 확인하고 그
// 타입의 배치 함수를 부른다. 객체 구획(InspectorSourceSections.cpp)과 거르기를 함께 쓴다.
namespace rocks::editor {

Result<bool> InspectorSource::FillGroup(Span<const ObjectHandle> objects, StringView what,
                                        TargetGroup& group) const noexcept {
    // 객체 거르기는 대상 거르기와 같다(중복·문서 밖·타입을 읽지 못함은 뺀다 — Warning).
    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    HashSet<ObjectHandle> seen(allocator_);
    bool commonBase = true;
    uint32 skipped = 0;
    for (const ObjectHandle object : objects) {
        auto added = seen.Add(object);
        if (!added) {
            return Result<bool>::Failure(added.Error());
        }

        if (added.Value() == InsertOutcome::AlreadyPresent) {
            continue;
        }

        if (!document_->Contains(object)) {
            ++skipped;
            continue;
        }

        auto type = registry.AcquireType(access, object);
        if (!type) {
            ++skipped;
            continue;
        }

        if (auto pushed = group.objects.TryPushBack(object); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        if (!group.type.IsValid()) {
            if (commonBase) {
                group.type = Move(type.Value());
            }

            continue;
        }

        auto widened = WidenBase(group.type, type.Value());
        if (!widened) {
            return Result<bool>::Failure(widened.Error());
        }

        commonBase = widened.Value();
    }

    if (skipped != 0) {
        Log::Warning(LogInspector,
                     "The Inspector skipped {Count} objects of {Name} that its document does not "
                     "hold or whose type could not be read",
                     skipped, what);
    }

    if (group.objects.IsEmpty() || !group.type.IsValid()) {
        Log::Warning(LogInspector,
                     "The Inspector shows no rows for {Name}: no objects with a common type", what);
        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

void InspectorSource::PrepareLayout(InspectorLayoutBuilder& layout) noexcept {
    if (refreshSignal_) {
        layout.SetRefreshSignal(WeakPtr<InspectorRefreshSignal>(refreshSignal_));
    }

    layout.SetRowUi(InspectorRowUi{.shaper = ui_.shaper,
                                   .platform = ui_.platform,
                                   .fontSize = ui_.fontSize,
                                   .assets = assets_});
}

Result<void>
InspectorSource::ResolveObjectFields(const InspectorLayoutBuilder& layout,
                                     const InspectorClassLayouts& registry,
                                     Array<UniquePtr<ObjectLayout>>& objects) noexcept {
    const TypeSchema& schema = base_.Schema();
    for (const InspectorLayoutBuilder::ObjectFields& recorded : layout.ObjectFieldSets()) {
        const Span<const char> tool = EffectiveToolName(schema.fields[recorded.field]);
        const StringView instance(tool.Data(), tool.Size());
        TargetGroup group{.objects = Array<ObjectHandle>(allocator_), .type = TypeLease{}};
        auto filled = FillGroup(recorded.objects.View(), instance, group);
        if (!filled) {
            return Result<void>::Failure(filled.Error());
        }

        // 묶음은 대상마다 하나씩 모두 있어야 한다. 파괴 대기처럼 빠진 것이 있는데 남은 것만 보이면
        // 고른 Actor 일부만 바뀐다(47.5.1절 1).
        if (!filled.Value() || group.objects.Size() != recorded.objects.Size()) {
            continue;
        }

        auto type = group.type.Clone();
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (auto kept = groups_.TryPushBack(Move(group)); !kept) {
            return kept;
        }

        // 객체 목록은 묶음 배열이 자라도 자리를 지킨다(안쪽 버퍼만 옮겨진다).
        auto made = UniquePtr<ObjectLayout>::TryMake(allocator_, allocator_, Move(type.Value()),
                                                     groups_.Last().objects.View(), Registry(),
                                                     Access(), instance);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        ObjectLayout& object = *made.Value();
        object.group = static_cast<uint32>(groups_.Size());
        object.field = recorded.field;
        PrepareLayout(object.layout);
        if (auto added = AddButtonRows(object.layout, object.type, object.group); !added) {
            return added;
        }

        if (auto applied = registry.Apply(object.layout, Registry().Types(), instanceLayouts_);
            !applied) {
            return applied;
        }

        if (auto pushed = objects.TryPushBack(Move(made.Value())); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
