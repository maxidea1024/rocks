#include "BtRuntimeScriptService.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Runtime/BtSearchData.h>
#include <Ai/BehaviorTree/Script/BtScriptService.generated.h>
#include <Ai/BehaviorTree/Script/BtScriptService.h>
#include <Ai/BehaviorTree/Services/BtServiceScriptNode.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Object/ScriptProxy.h>

// Sparks 스크립트 service 노드다(UE BTService_BlueprintBase — Docs/Design/AiRuntime 14.8절): 에셋
// 노드의 template 만들기, 통지, tick.
namespace rocks {

namespace {

// 재정의 가능 함수 이름이다(BtScriptServiceFunction 순서).
constexpr StringView ScriptServiceFunctionNames[] = {
    "ReceiveTick",       "ReceiveTickAi",       "ReceiveSearchStart",  "ReceiveSearchStartAi",
    "ReceiveActivation", "ReceiveActivationAi", "ReceiveDeactivation", "ReceiveDeactivationAi"};
static_assert(sizeof(ScriptServiceFunctionNames) / sizeof(ScriptServiceFunctionNames[0]) ==
              static_cast<usize>(BtScriptServiceFunction::Count));

// 기본 설명과 디자이너 설명 사이다(UE UBTService::GetStaticDescription "{이름}: {설명}").
constexpr StringView ServiceDescriptionSeparator = ": ";

} // namespace

// --- 에셋 노드 ---

BtServiceScriptNode::BtServiceScriptNode(Allocator& allocator) noexcept
    : BtService(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      customDescription(allocator)
#endif
{
    static_cast<void>(nodeName.TryAssign("Script Service"));
}

Result<UniquePtr<BtRuntimeNode>>
BtServiceScriptNode::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;

    const BtScriptBase base{"BtScriptService", TypeIdOf<BtScriptService>(),
                            ScriptServiceFunctionNames};
    auto binding = BtScriptBinding::Make(context, base, scriptClass.Id(), scriptValues);
    if (!binding) {
        return Created::Failure(binding.Error());
    }

    // CustomDescription은 편집기 데이터다(쿠킹 실행 노드는 기본 설명).
    String description(context.NodeAllocator());
#if ROCKS_WITH_EDITOR_DATA
    if (auto assigned = description.TryAssign(customDescription.View()); !assigned) {
        return Created::Failure(assigned.Error());
    }
#endif

    return context.MakeNode<BtRuntimeScriptService>(Move(binding.Value()), Move(description));
}

// --- 실행 노드 ---

BtRuntimeScriptService::BtRuntimeScriptService(BtScriptBinding binding, String description) noexcept
    : binding_(Move(binding)), description_(Move(description)) {
    // tick·탐색 알림 표지는 기반이 켠다.
    notifyBecomeRelevant_ = true;
    notifyCeaseRelevant_ = true;
}

void BtRuntimeScriptService::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                              BtMemoryInit reason) const noexcept {
    BtScriptNodeMemory& state = BtNodeMemory<BtScriptNodeMemory>::Initialize(memory, reason);
    binding_.InitializeInstance(owner, *this, memory, state, reason);
}

void BtRuntimeScriptService::CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
                                           BtMemoryClear reason) const noexcept {
    binding_.CleanupInstance(owner, BtNodeMemory<BtScriptNodeMemory>::Get(memory), reason);
}

void BtRuntimeScriptService::NotifyParentActivation(BtSearchData& search) const noexcept {
    bool ticks = false;
    bool searches = false;
    static_cast<void>(binding_.With(
        search.Owner(), *this, BtNodeMemory<BtScriptNodeMemory>::Get(search.NodeMemory(*this)),
        [&](BtScriptNode& script) noexcept {
            ticks = binding_.Implements(script, BtScriptServiceFunction::Tick);
            searches = binding_.Implements(script, BtScriptServiceFunction::SearchStart);
        }));
    BtRuntimeService::NotifyParentActivation(search, ticks, searches);
}

void BtRuntimeScriptService::OnSearchStart(BtSearchData& search) const noexcept {
    BehaviorTreeComponent& owner = search.Owner();
    static_cast<void>(binding_.With(
        owner, *this, BtNodeMemory<BtScriptNodeMemory>::Get(search.NodeMemory(*this)),
        [&](BtScriptNode& script) noexcept {
            binding_.Notify(
                script, BtScriptServiceFunction::SearchStart,
                [&](const auto& controller, const auto& pawn) noexcept {
                    return GeneratedType<BtScriptService>::RocksScriptCall_ReceiveSearchStartAi(
                        script, controller, pawn);
                },
                [&](const auto& actor) noexcept {
                    return GeneratedType<BtScriptService>::RocksScriptCall_ReceiveSearchStart(
                        script, actor);
                });
        }));
}

void BtRuntimeScriptService::OnBecomeRelevant(BehaviorTreeComponent& owner,
                                              uint8* memory) const noexcept {
    static_cast<void>(binding_.With(
        owner, *this, BtNodeMemory<BtScriptNodeMemory>::Get(memory),
        [&](BtScriptNode& script) noexcept {
            binding_.Notify(
                script, BtScriptServiceFunction::Activation,
                [&](const auto& controller, const auto& pawn) noexcept {
                    return GeneratedType<BtScriptService>::RocksScriptCall_ReceiveActivationAi(
                        script, controller, pawn);
                },
                [&](const auto& actor) noexcept {
                    return GeneratedType<BtScriptService>::RocksScriptCall_ReceiveActivation(script,
                                                                                             actor);
                });
        }));
}

void BtRuntimeScriptService::OnCeaseRelevant(BehaviorTreeComponent& owner,
                                             uint8* memory) const noexcept {
    // 꺼진 뒤 깨어날 비동기를 먼저 끊는다(UE AbortLatentActions).
    BtScriptBinding::CancelPendingCalls(owner, BtNodeMemory<BtScriptNodeMemory>::Get(memory));
    static_cast<void>(binding_.With(
        owner, *this, BtNodeMemory<BtScriptNodeMemory>::Get(memory),
        [&](BtScriptNode& script) noexcept {
            binding_.Notify(
                script, BtScriptServiceFunction::Deactivation,
                [&](const auto& controller, const auto& pawn) noexcept {
                    return GeneratedType<BtScriptService>::RocksScriptCall_ReceiveDeactivationAi(
                        script, controller, pawn);
                },
                [&](const auto& actor) noexcept {
                    return GeneratedType<BtScriptService>::RocksScriptCall_ReceiveDeactivation(
                        script, actor);
                });
        }));
}

void BtRuntimeScriptService::TickNode(BehaviorTreeComponent& owner, uint8* memory,
                                      float deltaSeconds) const noexcept {
    bool implemented = false;
    static_cast<void>(binding_.With(
        owner, *this, BtNodeMemory<BtScriptNodeMemory>::Get(memory),
        [&](BtScriptNode& script) noexcept {
            implemented = binding_.Implements(script, BtScriptServiceFunction::Tick);
            if (!implemented) {
                return;
            }

            BtRuntimeService::TickNode(owner, memory, deltaSeconds);
            binding_.Notify(
                script, BtScriptServiceFunction::Tick,
                [&](const auto& controller, const auto& pawn) noexcept {
                    return GeneratedType<BtScriptService>::RocksScriptCall_ReceiveTickAi(
                        script, controller, pawn, deltaSeconds);
                },
                [&](const auto& actor) noexcept {
                    return GeneratedType<BtScriptService>::RocksScriptCall_ReceiveTick(
                        script, actor, deltaSeconds);
                });
        }));

    // UE는 tick 구현이 없는 service를 tick하지 않는다. 공유 노드라 표지가 켜져 있으므로 난수를 쓰지
    // 않고 다음 간격까지 쉰다.
    if (!implemented) {
        SetNextTickTime(memory, Interval());
    }
}

Result<void> BtRuntimeScriptService::StaticDescription(String& out) const noexcept {
    auto base = BtRuntimeService::StaticDescription(out);
    if (!base || description_.IsEmpty()) {
        return base;
    }

    if (auto separated = out.TryAppend(ServiceDescriptionSeparator); !separated) {
        return separated;
    }

    return out.TryAppend(description_.View());
}

} // namespace rocks
