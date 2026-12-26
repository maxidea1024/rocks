#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks {

class BlackboardLayout;

// World 하나의 AI 공용 상태다(UE UAISystem — Docs/Design/AiRuntime 2.8절). AI1은 동기 blackboard
// 등록표만 가진다(behavior tree 관리자·perception은 AI2·AI5가 더한다). Game·Tryout·Preview World에
// 생긴다.
//
// 호스트가 World Subsystem 목록에 넣는다:
//   (void)config.worldSubsystems.TryPushBack(AiSystem::Type());
//
// 사용 예:
//   if (auto* ai = world.GetSubsystem<AiSystem>()) {
//       ai->ForEachBlackboardComponent(layout, [](ObjectHandle component) noexcept { ... });
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API AiSystem final : public WorldSubsystem {
public:
    explicit AiSystem(Allocator& allocator) noexcept;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "AiSystem", Game·Tryout·Preview·Editor World).
    static WorldSubsystemType Type() noexcept;

    // World가 닫힐 때 남은 등록을 비운다.
    void Deinitialize(World& world) noexcept override;

    // component를 layout 사슬의 모든 에셋 밑에 등록한다(UE RegisterBlackboardComponent — 부모마다
    // 재귀). 이미 있는 쌍은 건너뛴다. 오류: 할당 실패(이번에 더한 쌍은 되돌린다).
    Result<void> RegisterBlackboardComponent(const BlackboardLayout& layout,
                                             ObjectHandle component) noexcept;

    // layout 사슬의 모든 에셋 밑 등록을 푼다(없는 쌍은 건너뛴다 — UE
    // UnregisterBlackboardComponent).
    void UnregisterBlackboardComponent(const BlackboardLayout& layout,
                                       ObjectHandle component) noexcept;

    // layout 사슬의 에셋(자식부터) 밑에 등록된 component를 에셋마다 등록 순서로 돈다(UE
    // FBlackboardDataToComponentsIterator). 같은 component는 처음 한 번만 준다(UE는 자식·부모 밑에
    // 다 등록된 component를 두 번 준다). function은 `void(ObjectHandle) noexcept`이고, 도는 동안
    // 등록을 바꾸지 않는다(계약 — 바꾸면 Error 로그, 번호로 다시 읽으므로 메모리는 안전하지만
    // 대상을 건너뛰거나 두 번 줄 수 있다). 대상을 부르는 동안 등록이 바뀔 수 있으면 먼저 목록을
    // 모은다.
    template <class Function>
    void ForEachBlackboardComponent(const BlackboardLayout& layout,
                                    Function&& function) const noexcept {
        const IterationScope scope(*this);
        const usize chainLength = LayoutChainLength(layout);
        for (usize level = 0; level < chainLength; ++level) {
            const ObjectHandle asset = LayoutChainAsset(layout, level);
            for (usize index = 0; index < entries_.Size(); ++index) {
                if (entries_[index].asset == asset &&
                    !VisitedBefore(layout, level, index, entries_[index].component)) {
                    function(entries_[index].component);
                }
            }
        }
    }

    // asset 밑에 등록된 component 수다(진단·시험).
    usize BlackboardComponentCount(ObjectHandle asset) const noexcept;

    // AI 공용 난수의 기본 seed다(Docs/Design/AiRuntime 11.9절 — SetRandomSeed로 바꾼다).
    static constexpr uint64 DefaultAiRandomSeed = 0xa1eb5eedull;

    // AI 공용 난수다(UE UAISystem::GetRandomStream — EQS RandomBest 고르기와 Random data provider가
    // 나눈다, AID69).
    RandomStream& Random() noexcept {
        return random_;
    }

    void SetRandomSeed(uint64 seed) noexcept {
        random_.Seed(seed);
    }

private:
    struct BlackboardRegistration {
        ObjectHandle asset;
        ObjectHandle component;
    };

    static usize LayoutChainLength(const BlackboardLayout& layout) noexcept;
    static ObjectHandle LayoutChainAsset(const BlackboardLayout& layout, usize level) noexcept;
    // 사슬 (level, index) 앞 순서에서 component를 이미 줬는지다.
    bool VisitedBefore(const BlackboardLayout& layout, usize level, usize index,
                       ObjectHandle component) const noexcept;

    // ForEachBlackboardComponent 깊이를 센다(순회 중 등록 바꾸기 검출).
    struct IterationScope {
        explicit IterationScope(const AiSystem& system) noexcept : owner(system) {
            ++owner.iterationDepth_;
        }

        ~IterationScope() {
            --owner.iterationDepth_;
        }

        const AiSystem& owner;
    };

    // 순회 중이면 Error를 남긴다(계약 위반).
    void ReportChangeDuringIteration() const noexcept;

    // 등록 순서다(에셋 수·component 수가 작아 선형으로 찾는다).
    Array<BlackboardRegistration> entries_;
    mutable uint32 iterationDepth_ = 0;
    RandomStream random_{DefaultAiRandomSeed};
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::AiSystem, ROCKS_AI_API)
