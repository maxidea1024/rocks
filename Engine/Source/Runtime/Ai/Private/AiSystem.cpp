#include "AiLog.h"

#include <Ai/AiSystem.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <World/WorldTypes.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::AiSystem)

// World의 AI 공용 상태다(UE UAISystem — Docs/Design/AiRuntime 2.8절).
namespace rocks {

namespace {

// UE는 게임 World에서 AI 시스템을 만든다(UWorld::CreateAISystem). 편집·비활성 World는 만들지
// 않는다.
bool AiSystemWanted(const void* owner) noexcept {
    const auto* world = static_cast<const World*>(owner);
    const WorldKind kind = world->Kind();
    return kind == WorldKind::Game || kind == WorldKind::Tryout || kind == WorldKind::Preview;
}

} // namespace

AiSystem::AiSystem(Allocator& allocator) noexcept : entries_(allocator) {
}

WorldSubsystemType AiSystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<AiSystem>();
    type.name = "AiSystem";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<AiSystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &AiSystemWanted;
    return type;
}

void AiSystem::Deinitialize(World& world) noexcept {
    (void)world;
    entries_.Clear();
}

void AiSystem::ReportChangeDuringIteration() const noexcept {
    if (iterationDepth_ > 0) {
        Log::Error(LogBlackboard,
                   "Blackboard registrations changed while they were being iterated");
    }
}

Result<void> AiSystem::RegisterBlackboardComponent(const BlackboardLayout& layout,
                                                   ObjectHandle component) noexcept {
    ReportChangeDuringIteration();
    const usize before = entries_.Size();
    for (usize level = 0; level < layout.ChainLength(); ++level) {
        const ObjectHandle asset = layout.ChainAsset(level);
        bool present = false;
        for (const BlackboardRegistration& entry : entries_) {
            present = present || (entry.asset == asset && entry.component == component);
        }

        if (present) {
            continue;
        }

        auto pushed = entries_.TryPushBack(BlackboardRegistration{asset, component});
        if (!pushed) {
            // 이번에 더한 쌍을 되돌린다(끝에 붙였으므로 잘라 낸다).
            (void)entries_.TryResize(before);
            return pushed;
        }
    }

    return Result<void>::Success();
}

void AiSystem::UnregisterBlackboardComponent(const BlackboardLayout& layout,
                                             ObjectHandle component) noexcept {
    ReportChangeDuringIteration();
    for (usize level = 0; level < layout.ChainLength(); ++level) {
        const ObjectHandle asset = layout.ChainAsset(level);
        for (usize index = 0; index < entries_.Size(); ++index) {
            if (entries_[index].asset == asset && entries_[index].component == component) {
                // 등록 순서를 지킨다(동기 복사 원본은 처음 맞는 component다).
                (void)entries_.TryRemoveAt(index);
                break;
            }
        }
    }
}

usize AiSystem::BlackboardComponentCount(ObjectHandle asset) const noexcept {
    usize count = 0;
    for (const BlackboardRegistration& entry : entries_) {
        count += entry.asset == asset ? 1 : 0;
    }

    return count;
}

usize AiSystem::LayoutChainLength(const BlackboardLayout& layout) noexcept {
    return layout.ChainLength();
}

ObjectHandle AiSystem::LayoutChainAsset(const BlackboardLayout& layout, usize level) noexcept {
    return layout.ChainAsset(level);
}

bool AiSystem::VisitedBefore(const BlackboardLayout& layout, usize level, usize index,
                             ObjectHandle component) const noexcept {
    for (usize earlierLevel = 0; earlierLevel <= level; ++earlierLevel) {
        const ObjectHandle asset = layout.ChainAsset(earlierLevel);
        const usize end = earlierLevel == level ? index : entries_.Size();
        for (usize earlier = 0; earlier < end; ++earlier) {
            if (entries_[earlier].asset == asset && entries_[earlier].component == component) {
                return true;
            }
        }
    }

    return false;
}

} // namespace rocks
