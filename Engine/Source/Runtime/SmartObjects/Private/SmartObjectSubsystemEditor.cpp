#include "SmartObjectDrawSource.h"
#include "SmartObjectWorldState.h"
#include "SmartObjectsLog.h"
#include "SmartObjectsSettingsRegistration.h"

#include <Core/Math/Color.h>
#include <SmartObjects/SmartObjectComponent.generated.h>
#include <SmartObjects/SmartObjectComponent.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <World/Debug/LineBatcher.h>
#include <World/World.h>

// 레벨 에디터와 콘솔 명령이 쓰는 함수다: 편집 World에서 돌리기, 객체의 상자 그리기, 모두 풀고 다시
// 등록하기(Docs/Design/SmartObject 8.4–8.6절).
namespace rocks {

namespace {

// 기억한 컴포넌트 하나다.
struct ReleasedSmartObject {
    uint64 order = 0;
    ObjectHandle component;
};

} // namespace

// --- 편집 World에서 돌리기 ---

Result<void> SmartObjectSubsystem::StartInEditor() noexcept {
    if (auto writable = CheckWritable("StartInEditor"); !writable) {
        return writable;
    }

    if (world_->Kind() != WorldKind::Editor) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (state_->phase == SmartObjectPhase::Ending) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (IsRunning()) {
        return Result<void>::Success();
    }

    if (!AreSmartObjectsEnabled()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Start();
    return Result<void>::Success();
}

Result<void> SmartObjectSubsystem::StopInEditor() noexcept {
    if (auto writable = CheckWritable("StopInEditor"); !writable) {
        return writable;
    }

    if (world_->Kind() != WorldKind::Editor) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (!IsRunning()) {
        return Result<void>::Success();
    }

    Stop(true);
    // 등록한 동안 바뀐 정의를 지금 쓴다. 다시 로드하면 목록에서 빠지므로 복사해서 돈다.
    Array<ObjectHandle> waiting(allocator_);
    if (!waiting.TryReserve(state_->pending.Count())) {
        // 다음 시작이 등록하면서 한다.
        return Result<void>::Success();
    }

    for (const auto [component, order] : state_->pending) {
        (void)waiting.TryPushBack(component);
    }

    for (const ObjectHandle component : waiting) {
        (void)world_->With<SmartObjectComponent>(
            component, [](SmartObjectComponent& value) noexcept { value.UseEditedDefinition(); });
    }

    return Result<void>::Success();
}

bool SmartObjectSubsystem::IsRunning() const noexcept {
    return state_ && state_->phase == SmartObjectPhase::Running;
}

uint64 SmartObjectSubsystem::LayoutSerial() const noexcept {
    return state_ ? state_->layoutSerial : 0;
}

// --- 모두 풀고 다시 등록하기 ---

Result<usize> SmartObjectSubsystem::UnregisterAllComponents() noexcept {
    using Output = Result<usize>;
    if (auto running = CheckRunning("UnregisterAllComponents"); !running) {
        return Output::Failure(running.Error());
    }

    Array<SmartObjectHandle> objects(allocator_);
    if (auto listed = AppendObjects(objects); !listed) {
        return Output::Failure(listed.Error());
    }

    if (auto reserved =
            state_->released.Reserve(state_->released.Count() + RegisteredComponentCount());
        !reserved) {
        return Output::Failure(reserved.Error());
    }

    // 등록한 순서의 거꾸로 푼다.
    usize count = 0;
    for (usize index = objects.Size(); index > 0; --index) {
        const SmartObjectRuntime* const found = FindLive(objects[index - 1]);
        if (found == nullptr || found->component.IsNull()) {
            continue;
        }

        const ObjectHandle component = found->component;
        const uint64 order = found->serial;
        bool released = false;
        (void)world_->With<SmartObjectComponent>(
            component, [&](SmartObjectComponent& value) noexcept {
                released = Unregister(value).IsOk() && value.active_ && !value.object_.IsSet();
            });
        if (!released) {
            continue;
        }

        auto kept = state_->released.Insert(component, order);
        if (!kept) {
            return Output::Failure(kept.Error());
        }

        ++count;
    }

    return Output::Success(count);
}

Result<usize> SmartObjectSubsystem::RegisterReleasedComponents() noexcept {
    using Output = Result<usize>;
    if (auto running = CheckRunning("RegisterReleasedComponents"); !running) {
        return Output::Failure(running.Error());
    }

    Array<ReleasedSmartObject> waiting(allocator_);
    if (auto reserved = waiting.TryReserve(state_->released.Count()); !reserved) {
        return Output::Failure(reserved.Error());
    }

    for (const auto [component, order] : state_->released) {
        (void)waiting.TryPushBack(ReleasedSmartObject{order, component});
    }

    waiting.Sort([](const ReleasedSmartObject& left, const ReleasedSmartObject& right) noexcept {
        return left.order < right.order;
    });
    usize count = 0;
    for (const ReleasedSmartObject& item : waiting) {
        // 앞 컴포넌트의 event를 받은 쪽이 없앴거나 먼저 풀었으면 없다.
        if (!state_->released.Erase(item.component)) {
            continue;
        }

        (void)world_->With<SmartObjectComponent>(
            item.component, [&](SmartObjectComponent& value) noexcept {
                if (value.object_.IsSet()) {
                    return;
                }

                const auto registered = Register(value);
                count += registered ? 1 : 0;
                if (!registered) {
                    Log::Error(LogSmartObjects,
                               "The smart object of actor {Owner} is not registered: {Error}",
                               world_->GetEntityId(value.GetOwner()),
                               ErrorCodeName(registered.Error()));
                }
            });
    }

    return Output::Success(count);
}

// --- 그리기 ---

void SmartObjectSubsystem::DrawBounds(World& world, ObjectHandle, LineBatcher& out) noexcept {
    auto* const objects = world.GetSubsystem<SmartObjectSubsystem>();
    if (objects == nullptr || !objects->state_ || !AreSmartObjectsDrawn()) {
        return;
    }

    for (SmartObjectRuntime& object : objects->state_->objects) {
        if (object.destroying) {
            continue;
        }

        objects->RefreshTransform(object);
        out.DrawBox(object.definition->LocalBounds(), object.transform.ToMatrix(), Color::Blue(),
                    DebugDepthGroup::World);
    }
}

} // namespace rocks
