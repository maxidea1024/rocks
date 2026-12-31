#include "../AiLog.h"
#include "BlackboardKeyRules.h"

#include <Ai/AiSystem.h>
#include <Ai/AiSystemSwitch.h>
#include <Ai/AiTypes.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardData.generated.h>
#include <AssetRuntime/AssetManager.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/Ai/AiBlackboardBase.generated.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Gameplay/Ai/BrainComponent.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Atomics.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// blackboard component다(UE UBlackboardComponent — Docs/Design/AiRuntime 2.5절).
namespace rocks {

namespace {

// 값 블록 할당 표지다(0 = 일반).
constexpr uint32 BlackboardValueAllocationTag = 0;

// 동기 key 전파에 쓰는 값 사본이다(UE는 SetValue 인자 사본을 퍼뜨린다 — Docs/Design/AiRuntime
// 2.12절). 쓰는 쪽 값 블록을 가리키지 않으므로 상대 관찰자가 쓰는 쪽을 다시 쓰거나 다시 초기화해도
// 남은 상대가 처음 값을 받는다. 값 크기 0(빈 Struct key)이면 Source()가 null이다.
class BlackboardSyncedValue {
public:
    BlackboardSyncedValue(const BlackboardKeyType& type, Allocator& allocator) noexcept
        : type_(type), allocator_(allocator) {
    }

    BlackboardSyncedValue(const BlackboardSyncedValue&) = delete;
    BlackboardSyncedValue& operator=(const BlackboardSyncedValue&) = delete;

    ~BlackboardSyncedValue() {
        if (memory_ != nullptr) {
            if (constructed_) {
                blackboard::DestroyValue(type_, memory_);
            }

            (void)allocator_.Deallocate(memory_);
        }
    }

    // value(같은 key 설정의 값)를 복사한다. 실패: 할당·복사 오류(사본 없음).
    Result<void> Capture(const void* value, const blackboard::ValueContext& context) noexcept {
        const usize size = blackboard::ValueSize(type_);
        if (size == 0) {
            return Result<void>::Success();
        }

        auto memory = allocator_.Allocate(size, blackboard::ValueAlignment(type_),
                                          BlackboardValueAllocationTag);
        if (!memory) {
            return Result<void>::Failure(memory.Error());
        }

        memory_ = memory.Value();
        if (auto made = blackboard::ConstructDefault(type_, memory_, allocator_); !made) {
            return made;
        }

        constructed_ = true;
        StringView text;
        const void* source = value;
        if (type_.kind == BlackboardKeyKind::String) {
            text = static_cast<const String*>(value)->View();
            source = &text;
        }

        bool changed = false;
        if (auto copied = blackboard::AssignValue(type_, memory_, source, context, changed);
            !copied) {
            return copied;
        }

        if (type_.kind == BlackboardKeyKind::String) {
            view_ = static_cast<const String*>(memory_)->View();
        }

        return Result<void>::Success();
    }

    // AssignValue의 source다(String이면 사본의 StringView).
    const void* Source() const noexcept {
        if (memory_ == nullptr || !constructed_) {
            return nullptr;
        }

        return type_.kind == BlackboardKeyKind::String ? static_cast<const void*>(&view_) : memory_;
    }

private:
    const BlackboardKeyType& type_;
    Allocator& allocator_;
    void* memory_ = nullptr;
    bool constructed_ = false;
    StringView view_;
};

// brain의 AI 주인이 other와 동기하자고 하는지다(ShouldSyncWithBlackboard의 한쪽). brain이 없으면
// 참, brain은 있는데 AI 주인이 없으면 거짓이다.
bool BlackboardBrainAllowsSync(World& world, ObjectHandle brain,
                               const BlackboardComponent& other) noexcept {
    if (brain.IsNull()) {
        return true;
    }

    auto owner = world.With<BrainComponent>(
        brain, [](BrainComponent& value) noexcept { return value.AiOwner(); });
    if (!owner || owner.Value().IsNull()) {
        return false;
    }

    auto allowed =
        world.With<AiController>(owner.Value(), [&other](AiController& controller) noexcept {
            return controller.ShouldSyncBlackboardWith(other);
        });
    return allowed && allowed.Value();
}

// actor root의 월드 회전(root가 없으면 0)이다(UE GetActorRotation).
Rotator<double> BlackboardActorRotation(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return Rotator<double>();
    }

    auto rotation = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldQuaternion(); });
    if (!rotation) {
        return Rotator<double>();
    }

    auto rotator = Rotator<double>::TryFromQuaternion(rotation.Value());
    return rotator ? rotator.Value() : Rotator<double>();
}

// ASCII 대소문자를 무시한 사전순 비교다(UE FString operator< — Stricmp).
bool BlackboardTextLessIgnoringCase(StringView left, StringView right) noexcept {
    const usize count = left.ByteCount() < right.ByteCount() ? left.ByteCount() : right.ByteCount();
    for (usize index = 0; index < count; ++index) {
        char a = left.Data()[index];
        char b = right.Data()[index];
        a = (a >= 'A' && a <= 'Z') ? static_cast<char>(a - 'A' + 'a') : a;
        b = (b >= 'A' && b <= 'Z') ? static_cast<char>(b - 'A' + 'a') : b;
        if (a != b) {
            return static_cast<unsigned char>(a) < static_cast<unsigned char>(b);
        }
    }

    return left.ByteCount() < right.ByteCount();
}

} // namespace

BlackboardComponent::BlackboardComponent(Allocator& allocator) noexcept
    : AiBlackboardBase(allocator), defaultBlackboardAsset_(allocator), allocator_(&allocator),
      observers_(allocator), queuedUpdates_(allocator) {
}

BlackboardComponent::~BlackboardComponent() noexcept {
    DestroyValues();
}

// --- 초기화 ---

Result<void>
BlackboardComponent::InitializeBlackboard(SharedPtr<const BlackboardLayout> layout) noexcept {
    if (!layout) {
        Log::Error(LogBlackboard, "Blackboard can't be initialized with a null layout");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 같은 에셋이면 모은 값을 지킨다(UE).
    if (layout_ && layout_->Asset() == layout->Asset()) {
        return Result<void>::Success();
    }

    // AI를 끈 맵에서는 blackboard를 만들지 않는다. 맵이 고른 상태이므로 Warning이 아니다(UE도
    // AISystem이 없으면 조용히 실패한다).
    if (HasWorld() && !IsAiSystemEnabled(GetWorld())) {
        Log::Info(LogBlackboard,
                  "Blackboard {Asset} is not initialized: the AI system is disabled in World "
                  "Settings",
                  layout->AssetName());
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    UnregisterFromAiSystem();
    DestroyValues();

    const BlackboardLayout& next = *layout;
    void* block = nullptr;
    if (next.ValueBytes() != 0) {
        auto allocated = allocator_->Allocate(next.ValueBytes(), next.ValueAlignment(),
                                              BlackboardValueAllocationTag);
        if (!allocated) {
            return Result<void>::Failure(allocated.Error());
        }

        block = allocated.Value();
    }

    // 번호 순으로 기본값을 만든다. 실패하면 만든 값을 소멸한다.
    for (BlackboardKey key = 0; key < next.NumKeys(); ++key) {
        const BlackboardKeyType& type = *next.KeyType(key);
        auto constructed = blackboard::ConstructDefault(
            type, static_cast<uint8*>(block) + next.ValueOffset(key), *allocator_);
        if (constructed) {
            continue;
        }

        for (BlackboardKey made = 0; made < key; ++made) {
            blackboard::DestroyValue(*next.KeyType(made),
                                     static_cast<uint8*>(block) + next.ValueOffset(made));
        }

        if (block) {
            (void)allocator_->Deallocate(block);
        }

        return constructed;
    }

    values_ = block;
    layout_ = Move(layout);
    if (!layout_->HasSynchronizedKeys()) {
        return Result<void>::Success();
    }

    auto populated = PopulateSynchronizedKeys();
    if (!populated) {
        UnregisterFromAiSystem();
        DestroyValues();
        return populated;
    }

    return Result<void>::Success();
}

Result<void> BlackboardComponent::PopulateSynchronizedKeys() noexcept {
    AiSystem* ai = HasWorld() ? GetWorld().GetSubsystem<AiSystem>() : nullptr;
    if (!ai) {
        Log::Error(LogBlackboard,
                   "Blackboard asset ({Asset}) has synchronized keys but the world has no AiSystem",
                   layout_->AssetName());
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto registered = ai->RegisterBlackboardComponent(*layout_, Handle());
    if (!registered) {
        return registered;
    }

    registeredWithAiSystem_ = true;

    // UE PopulateSynchronizedKeys: 처음으로 동기할 blackboard에서 자기 에셋 key 중 동기 key 값을
    // 복사한다(부모 사슬 key는 복사하지 않는다 — UE BlackboardAsset->Keys). 통지하지 않는다.
    World& world = GetWorld();
    const ObjectHandle self = Handle();
    bool copiedFromSource = false;
    ErrorCode failure = ErrorCode::None;
    ai->ForEachBlackboardComponent(*layout_, [&](ObjectHandle otherHandle) noexcept {
        if (copiedFromSource || otherHandle == self || failure != ErrorCode::None) {
            return;
        }

        auto visited = world.With<BlackboardComponent>(
            otherHandle, [&](BlackboardComponent& other) noexcept -> Result<void> {
                if (!other.layout_ || !ShouldSyncWithBlackboard(other)) {
                    return Result<void>::Success();
                }

                copiedFromSource = true;
                const usize first = layout_->ChainFirstKey(0);
                const usize count = layout_->ChainKeyCount(0);
                for (usize index = first; index < first + count; ++index) {
                    const BlackboardKey key = static_cast<BlackboardKey>(index);
                    if (!layout_->IsKeyInstanceSynced(key)) {
                        continue;
                    }

                    const BlackboardKey otherKey = other.KeyId(layout_->KeyName(key));
                    const BlackboardKeyType& type = *layout_->KeyType(key);
                    if (otherKey == InvalidBlackboardKey ||
                        !other.IsKeyOfKind(otherKey, type.kind) ||
                        other.KeyStructType(otherKey) != type.StructType()) {
                        continue;
                    }

                    const void* source = other.ValuePointer(otherKey);
                    StringView text;
                    if (type.kind == BlackboardKeyKind::String) {
                        text = static_cast<const String*>(source)->View();
                        source = &text;
                    }

                    bool changed = false;
                    auto copied = blackboard::AssignValue(type, ValuePointer(key), source,
                                                          Context(), changed);
                    if (!copied) {
                        return copied;
                    }
                }

                return Result<void>::Success();
            });
        if (!visited) {
            Log::Warning(LogBlackboard,
                         "Synchronized blackboard component can't be borrowed ({Code})",
                         ErrorCodeName(visited.Error()));
            if (visited.Error() == ErrorCode::OutOfMemory) {
                failure = visited.Error();
            }
        }
    });

    return failure == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failure);
}

void BlackboardComponent::UnregisterFromAiSystem() noexcept {
    if (!registeredWithAiSystem_) {
        return;
    }

    registeredWithAiSystem_ = false;
    AiSystem* ai = HasWorld() ? GetWorld().GetSubsystem<AiSystem>() : nullptr;
    if (ai && layout_) {
        ai->UnregisterBlackboardComponent(*layout_, Handle());
    }
}

void BlackboardComponent::DestroyValues() noexcept {
    if (layout_ && values_) {
        for (BlackboardKey key = 0; key < layout_->NumKeys(); ++key) {
            blackboard::DestroyValue(*layout_->KeyType(key), ValuePointer(key));
        }
    }

    if (values_) {
        (void)allocator_->Deallocate(values_);
        values_ = nullptr;
    }

    layout_.Reset();
}

Result<void> BlackboardComponent::OnRegister() noexcept {
    // UE InitializeComponent: 주인 Actor의 brain을 찾아 둔다(brain이 blackboard를 캐시하는 쪽은
    // AI2).
    if (brain_.IsNull() && !GetOwner().IsNull()) {
        brain_ = GetWorld().FindComponent<BrainComponent>(GetOwner());
    }

    // UE InitializeComponent: BlackboardAsset이 없으면 DefaultBlackboardAsset으로 초기화한다.
    // Rocks는 soft 참조라 로드를 요청하고 준비 통지에서 넣는다(2.11.2절).
    if (!defaultBlackboardAsset_.IsNull()) {
        if (layout_) {
            LogIgnoredDefaultBlackboard();
        } else {
            RequestDefaultBlackboard();
        }
    }

    return Result<void>::Success();
}

void BlackboardComponent::OnUnregister() noexcept {
    // UE UninitializeComponent.
    ReleaseDefaultBlackboard();
    UnregisterFromAiSystem();
    DestroyValues();
}

bool BlackboardComponent::IsReadyToStart() const noexcept {
    return !IsDefaultBlackboardLoadPending();
}

// --- 기본 에셋 ---

namespace {

// 기본 blackboard 에셋의 공유 사본이다(EngineRuntime 33.5절 ERD81 — 같은 에셋 객체의 통지들이
// 나눈다).
struct BlackboardLayoutShared final : ComponentAssetShared {
    SharedPtr<const BlackboardLayout> layout;
};

// 통지의 에셋으로 공유 사본을 찾거나 만든다(에셋 범위 — 33.4절). 오류: 사본 만들기의 오류(원인
// 로그는 BuildBlackboardLayout이 남긴다), 에셋 열기 오류.
Result<SharedPtr<const BlackboardLayout>>
ReadSharedBlackboardLayout(const ComponentAssetReady& ready) noexcept {
    using Output = Result<SharedPtr<const BlackboardLayout>>;
    if (SharedPtr<const BlackboardLayoutShared> found =
            ready.loader->FindShared<BlackboardLayoutShared>(ready)) {
        return Output::Success(found->layout);
    }

    ErrorCode failure = ErrorCode::None;
    SharedPtr<const BlackboardLayout> layout;
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        auto built =
            BuildBlackboardLayout(registry, registry.OwnerAccess(), object, *ready.allocator);
        if (built) {
            layout = Move(built.Value());
        } else {
            failure = built.Error();
        }
    });
    if (!opened) {
        failure = opened.Error();
    }

    if (failure != ErrorCode::None) {
        return Output::Failure(failure);
    }

    auto shared = SharedPtr<BlackboardLayoutShared>::TryMake(*ready.allocator);
    if (shared) {
        shared.Value()->layout = layout;
        if (auto added = ready.loader->AddShared(ready, Move(shared.Value())); !added) {
            Log::Warning(LogBlackboard, "Blackboard {Asset} layout is not shared: {Error}",
                         ready.asset, ErrorCodeName(added.Error()));
        }
    } else {
        Log::Warning(LogBlackboard, "Blackboard {Asset} layout is not shared: {Error}", ready.asset,
                     ErrorCodeName(shared.Error()));
    }

    return Output::Success(Move(layout));
}

} // namespace

Result<void> BlackboardComponent::SetDefaultBlackboardAsset(
    const SoftObjectRef<BlackboardData>& asset) noexcept {
    return defaultBlackboardAsset_.TryAssign(asset);
}

bool BlackboardComponent::IsDefaultBlackboardLoadPending() const noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return false;
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(Handle(), ComponentBlackboardAssetSlot);
}

void BlackboardComponent::LogIgnoredDefaultBlackboard() const noexcept {
    // UE UE_CVLOG(Log) 문구 그대로다.
    Log::Info(LogBlackboard,
              "InitializeComponent called while BlackboardAsset is not null (set to {Current}). "
              "Assuming it's been set via InitializeBlackboard prior to RegisterComponent call. "
              "Ignoring DefaultBlackboardAsset {Default}",
              layout_ ? layout_->AssetName() : StringView("None"), defaultBlackboardAsset_.asset);
}

void BlackboardComponent::RequestDefaultBlackboard() noexcept {
    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(EngineRuntime 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogBlackboard,
                         "Blackboard {Asset} is not loaded: the world has no ComponentAssetLoader "
                         "bound to an AssetManager",
                         defaultBlackboardAsset_.asset);
        }

        return;
    }

    if (defaultBlackboardAsset_.objectPath.ByteCount() != 0) {
        Log::Warning(LogBlackboard,
                     "Blackboard {Asset} is not loaded: sub-object paths are not supported",
                     defaultBlackboardAsset_.asset);
        return;
    }

    auto requested =
        loader->Request(Handle(), ComponentBlackboardAssetSlot, defaultBlackboardAsset_.asset,
                        GeneratedType<BlackboardData>::Id(), &OnDefaultBlackboardReady);
    if (!requested) {
        Log::Warning(LogBlackboard, "Blackboard {Asset} could not be requested: {Error}",
                     defaultBlackboardAsset_.asset, ErrorCodeName(requested.Error()));
    }
}

void BlackboardComponent::ReleaseDefaultBlackboard() noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), ComponentBlackboardAssetSlot);
    }
}

void BlackboardComponent::OnDefaultBlackboardReady(const ComponentAssetReady& ready) noexcept {
    // 이미 값을 담은 blackboard의 key 배치는 바꾸지 않는다(UE와 같다 — 다음 초기화가 새 판을 쓴다).
    // 앞의 통지가 실패였으면 아래에서 처음처럼 넣는다.
    if (ready.refreshed) {
        bool initialized = false;
        (void)ready.world->With<BlackboardComponent>(
            ready.component, [&initialized](const BlackboardComponent& component) noexcept {
                initialized = static_cast<bool>(component.layout_);
            });
        if (initialized) {
            return;
        }
    }

    // 1) 에셋 범위에서 공유 사본을 찾거나 만든다(33.4·33.5절).
    ErrorCode error = ready.error;
    SharedPtr<const BlackboardLayout> layout;
    if (error == ErrorCode::None) {
        auto read = ReadSharedBlackboardLayout(ready);
        if (read) {
            layout = Move(read.Value());
        } else {
            error = read.Error();
        }
    }

    // 2) 범위를 나와 World 범위에서 넣는다. component가 이미 사라졌으면 With가 실패한다(무동작).
    (void)ready.world->With<BlackboardComponent>(
        ready.component, [&](BlackboardComponent& component) noexcept {
            if (error != ErrorCode::None) {
                // 사본 없이 둔다(UE의 null 기본 에셋 — 33.4절 실패는 준비로 친다).
                Log::Warning(LogBlackboard, "Blackboard {Asset} failed to load: {Error}",
                             ready.asset, ErrorCodeName(error));
                return;
            }

            component.ApplyLoadedDefaultBlackboard(ready.asset, Move(layout));
        });
}

void BlackboardComponent::ApplyLoadedDefaultBlackboard(
    const AssetId& requested, SharedPtr<const BlackboardLayout> layout) noexcept {
    // 늦게 끝난 옛 요청이 바뀐 기본 에셋 자리에 들어가지 않게 대조한다(ERD64).
    if (defaultBlackboardAsset_.asset != requested ||
        defaultBlackboardAsset_.objectPath.ByteCount() != 0) {
        return;
    }

    // 대기 중 InitializeBlackboard가 사본을 넣었으면 UE처럼 기본 에셋을 무시한다.
    if (layout_) {
        LogIgnoredDefaultBlackboard();
        return;
    }

    if (auto initialized = InitializeBlackboard(Move(layout)); !initialized) {
        if (HasWorld() && !IsAiSystemEnabled(GetWorld())) {
            return;
        }

        Log::Warning(LogBlackboard, "Blackboard {Asset} can't initialize the component: {Error}",
                     requested, ErrorCodeName(initialized.Error()));
        return;
    }

    // UE는 하드 참조라 Possess(SetPawn) 전에 사본이 있다. 늦게 왔으면 주인 AiController의 Pawn을
    // SelfActor에 넣어 결과를 같게 한다(6.7절).
    if (!HasWorld() || GetOwner().IsNull()) {
        return;
    }

    auto pawn = GetWorld().With<AiController>(
        GetOwner(), [](AiController& controller) noexcept { return controller.PawnHandle(); });
    if (pawn && !pawn.Value().IsNull()) {
        SetSelfActor(pawn.Value());
    }
}

void BlackboardComponent::SetSelfActor(ObjectHandle actor) noexcept {
    if (!layout_) {
        return;
    }

    // key 이름은 에셋 Registry pool의 Name이다. 그 pool에 없으면 SelfActor key도 없다.
    NamePool* names = layout_->Names();
    auto selfName = names != nullptr ? names->TryFind(BlackboardData::SelfKeyName)
                                     : Result<Name>::Failure(ErrorCode::NotFound);
    const BlackboardKey key = selfName ? layout_->KeyId(selfName.Value()) : InvalidBlackboardKey;
    if (key == InvalidBlackboardKey) {
        return;
    }

    if (auto written = SetValueAsObject(key, actor); !written) {
        Log::Warning(LogBlackboard, "Blackboard ({Asset}) can't set {Key}: {Error}",
                     layout_->AssetName(), BlackboardData::SelfKeyName,
                     ErrorCodeName(written.Error()));
    }
}

bool BlackboardComponent::IsRelatedToLayout(const BlackboardLayout& layout) const noexcept {
    return layout_ && layout_->IsRelatedTo(layout);
}

bool BlackboardComponent::IsBlackboardRelatedTo(const AiBlackboardBase& other) const noexcept {
    return layout_ && other.IsRelatedToLayout(*layout_);
}

// --- key 정보 ---

BlackboardKey BlackboardComponent::KeyId(Name name) const noexcept {
    return layout_ ? layout_->KeyId(name) : InvalidBlackboardKey;
}

Name BlackboardComponent::KeyName(BlackboardKey key) const noexcept {
    return layout_ ? layout_->KeyName(key) : Name{};
}

const BlackboardKeyType* BlackboardComponent::KeyType(BlackboardKey key) const noexcept {
    return layout_ ? layout_->KeyType(key) : nullptr;
}

uint32 BlackboardComponent::NumKeys() const noexcept {
    return layout_ ? layout_->NumKeys() : 0;
}

bool BlackboardComponent::IsValidKey(BlackboardKey key) const noexcept {
    return layout_ && layout_->IsValidKey(key);
}

bool BlackboardComponent::IsKeyInstanceSynced(BlackboardKey key) const noexcept {
    return layout_ && layout_->IsKeyInstanceSynced(key);
}

bool BlackboardComponent::IsKeyOfKind(BlackboardKey key, BlackboardKeyKind kind) const noexcept {
    const BlackboardKeyType* type = KeyType(key);
    return type && type->kind == kind;
}

bool BlackboardComponent::IsCompatibleWith(const BlackboardLayout& test) const noexcept {
    if (!layout_) {
        return false;
    }

    const ObjectHandle testAsset = test.Asset();
    const usize testFirst = test.ChainFirstKey(0);
    const uint32 testCount = test.ChainKeyCount(0);
    for (usize level = 0; level < layout_->ChainLength(); ++level) {
        if (layout_->ChainAsset(level) == testAsset) {
            return true;
        }

        if (layout_->ChainKeyCount(level) != testCount) {
            continue;
        }

        // UE It->Keys == TestAsset->Keys(FBlackboardEntry::operator== — 이름과 종류).
        const usize first = layout_->ChainFirstKey(level);
        bool same = true;
        for (uint32 offset = 0; offset < testCount && same; ++offset) {
            const BlackboardLayoutKey* mine =
                layout_->Key(static_cast<BlackboardKey>(first + offset));
            const BlackboardLayoutKey* theirs =
                test.Key(static_cast<BlackboardKey>(testFirst + offset));
            same = mine->name == theirs->name && mine->type.kind == theirs->type.kind;
        }

        if (same) {
            return true;
        }
    }

    return false;
}

// --- 값 위치 ---

blackboard::ValueContext BlackboardComponent::Context() const noexcept {
    blackboard::ValueContext context;
    context.allocator = allocator_;
    if (HasWorld()) {
        World& world = GetWorld();
        context.world = &world;
        context.types = &world.Objects().Types();
        context.names = world.Objects().Names();
    }

    if (layout_ && layout_->Names()) {
        context.names = layout_->Names();
    }

    return context;
}

void* BlackboardComponent::ValuePointer(BlackboardKey key) const noexcept {
    return static_cast<uint8*>(values_) + layout_->ValueOffset(key);
}

void* BlackboardComponent::TypedValue(BlackboardKey key, BlackboardKeyKind kind) const noexcept {
    if (!layout_ || !layout_->IsValidKey(key) || layout_->KeyType(key)->kind != kind) {
        return nullptr;
    }

    return ValuePointer(key);
}

// --- 읽기 ---

bool BlackboardComponent::GetValueAsBool(BlackboardKey key) const noexcept {
    const void* value = TypedValue(key, BlackboardKeyKind::Bool);
    return value ? *static_cast<const bool*>(value) : false;
}

bool BlackboardComponent::GetValueAsBool(Name name) const noexcept {
    return GetValueAsBool(KeyId(name));
}

int32 BlackboardComponent::GetValueAsInt(BlackboardKey key) const noexcept {
    const void* value = TypedValue(key, BlackboardKeyKind::Int);
    return value ? *static_cast<const int32*>(value) : 0;
}

int32 BlackboardComponent::GetValueAsInt(Name name) const noexcept {
    return GetValueAsInt(KeyId(name));
}

float BlackboardComponent::GetValueAsFloat(BlackboardKey key) const noexcept {
    const void* value = TypedValue(key, BlackboardKeyKind::Float);
    return value ? *static_cast<const float*>(value) : 0.0f;
}

float BlackboardComponent::GetValueAsFloat(Name name) const noexcept {
    return GetValueAsFloat(KeyId(name));
}

uint8 BlackboardComponent::GetValueAsEnum(BlackboardKey key) const noexcept {
    const void* value = TypedValue(key, BlackboardKeyKind::Enum);
    return value ? *static_cast<const uint8*>(value) : static_cast<uint8>(0);
}

uint8 BlackboardComponent::GetValueAsEnum(Name name) const noexcept {
    return GetValueAsEnum(KeyId(name));
}

Name BlackboardComponent::GetValueAsName(BlackboardKey key) const noexcept {
    const void* value = TypedValue(key, BlackboardKeyKind::Name);
    return value ? *static_cast<const Name*>(value) : Name{};
}

Name BlackboardComponent::GetValueAsName(Name name) const noexcept {
    return GetValueAsName(KeyId(name));
}

StringView BlackboardComponent::GetValueAsString(BlackboardKey key) const noexcept {
    const void* value = TypedValue(key, BlackboardKeyKind::String);
    return value ? static_cast<const String*>(value)->View() : StringView();
}

StringView BlackboardComponent::GetValueAsString(Name name) const noexcept {
    return GetValueAsString(KeyId(name));
}

Vec3d BlackboardComponent::GetValueAsVector(BlackboardKey key) const noexcept {
    const void* value = TypedValue(key, BlackboardKeyKind::Vector);
    return value ? *static_cast<const Vec3d*>(value) : AiInvalidLocation;
}

Vec3d BlackboardComponent::GetValueAsVector(Name name) const noexcept {
    return GetValueAsVector(KeyId(name));
}

Rotator<double> BlackboardComponent::GetValueAsRotator(BlackboardKey key) const noexcept {
    const void* value = TypedValue(key, BlackboardKeyKind::Rotator);
    return value ? *static_cast<const Rotator<double>*>(value) : AiInvalidRotation;
}

Rotator<double> BlackboardComponent::GetValueAsRotator(Name name) const noexcept {
    return GetValueAsRotator(KeyId(name));
}

ObjectHandle BlackboardComponent::GetValueAsObject(BlackboardKey key) const noexcept {
    const void* value = TypedValue(key, BlackboardKeyKind::Object);
    if (!value) {
        return ObjectHandle{};
    }

    const ObjectHandle object = *static_cast<const ObjectHandle*>(value);
    return blackboard::IsObjectAlive(Context(), object) ? object : ObjectHandle{};
}

ObjectHandle BlackboardComponent::GetValueAsObject(Name name) const noexcept {
    return GetValueAsObject(KeyId(name));
}

Guid BlackboardComponent::GetValueAsClass(BlackboardKey key) const noexcept {
    const void* value = TypedValue(key, BlackboardKeyKind::Class);
    return value ? *static_cast<const Guid*>(value) : Guid{};
}

Guid BlackboardComponent::GetValueAsClass(Name name) const noexcept {
    return GetValueAsClass(KeyId(name));
}

const void* BlackboardComponent::GetValueAsStruct(BlackboardKey key,
                                                  const TypeId& structType) const noexcept {
    // UE GetValue<UBlackboardKeyType_Struct>: 형식이 다르면 빈 view다.
    if (structType == TypeId{} || KeyStructType(key) != structType) {
        return nullptr;
    }

    return ValuePointer(key);
}

const void* BlackboardComponent::GetValueAsStruct(Name name,
                                                  const TypeId& structType) const noexcept {
    return GetValueAsStruct(KeyId(name), structType);
}

TypeId BlackboardComponent::KeyStructType(BlackboardKey key) const noexcept {
    const BlackboardKeyType* type = KeyType(key);
    return type ? type->StructType() : TypeId{};
}

// --- 쓰기 ---

Result<void> BlackboardComponent::SetValue(BlackboardKey key, BlackboardKeyKind kind,
                                           const void* source, const TypeId& structType) noexcept {
    if (!layout_ || !layout_->IsValidKey(key)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const BlackboardKeyType& type = *layout_->KeyType(key);
    if (type.kind != kind) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (kind == BlackboardKeyKind::Struct) {
        // UE Struct SetValue: struct 형식이 같아야 한다(struct 없는 key는 늘 거부).
        if (type.StructType() == TypeId{} || type.StructType() != structType) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (!source) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    bool changed = false;
    auto assigned = blackboard::AssignValue(type, ValuePointer(key), source, Context(), changed);
    if (!assigned || !changed) {
        return assigned;
    }

    // 통지 안에서 관찰자가 이 blackboard를 다시 초기화하면 같은 번호가 다른 key라 전파하지 않는다.
    const BlackboardLayout* notified = layout_.Get();
    NotifyObservers(key);
    if (layout_.Get() != notified) {
        Log::Info(LogBlackboard,
                  "Synchronized blackboard key was not propagated: an observer reinitialized the "
                  "blackboard");
        return Result<void>::Success();
    }

    if (layout_ && layout_->HasSynchronizedKeys() && layout_->IsKeyInstanceSynced(key)) {
        return PropagateSyncedValue(key);
    }

    return Result<void>::Success();
}

Result<void> BlackboardComponent::SetValueByName(Name name, BlackboardKeyKind kind,
                                                 const void* source) noexcept {
    return SetValue(KeyId(name), kind, source);
}

Result<void> BlackboardComponent::PropagateSyncedValue(BlackboardKey key) noexcept {
    AiSystem* ai = HasWorld() ? GetWorld().GetSubsystem<AiSystem>() : nullptr;
    if (!ai) {
        Log::Error(LogBlackboard,
                   "Synchronized blackboard key can't be propagated: the world has no AiSystem");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    World& world = GetWorld();
    const ObjectHandle self = Handle();
    const Name keyName = layout_->KeyName(key);
    const BlackboardKeyKind kind = layout_->KeyType(key)->kind;
    const TypeId structType = layout_->KeyType(key)->StructType();
    // 관찰자가 이 blackboard를 다시 초기화해도 사본이 살아 있게 쥔다.
    const SharedPtr<const BlackboardLayout> layout = layout_;
    // 전파할 값의 사본이다(UE는 SetValue 인자 사본을 퍼뜨린다). 상대 관찰자가 이 blackboard 값을
    // 다시 쓰거나 다시 초기화해도 남은 상대는 처음 값을 받는다.
    BlackboardSyncedValue snapshot(*layout->KeyType(key), *allocator_);
    if (auto captured = snapshot.Capture(ValuePointer(key), Context()); !captured) {
        Log::Error(LogBlackboard, "Synchronized blackboard key can't be propagated ({Code})",
                   ErrorCodeName(captured.Error()));
        return captured;
    }

    if (snapshot.Source() == nullptr) {
        // 빈 Struct key(값 크기 0)는 퍼뜨릴 값이 없다.
        return Result<void>::Success();
    }

    // 대상을 먼저 모은다(관찰자가 등록을 바꿀 수 있다).
    Array<ObjectHandle> targets(*allocator_);
    ErrorCode failure = ErrorCode::None;
    ai->ForEachBlackboardComponent(*layout, [&](ObjectHandle otherHandle) noexcept {
        if (otherHandle != self && failure == ErrorCode::None) {
            if (auto pushed = targets.TryPushBack(otherHandle); !pushed) {
                failure = pushed.Error();
            }
        }
    });
    if (failure != ErrorCode::None) {
        Log::Error(LogBlackboard, "Synchronized blackboard key can't be propagated ({Code})",
                   ErrorCodeName(failure));
        return Result<void>::Failure(failure);
    }

    const void* source = snapshot.Source();
    for (const ObjectHandle otherHandle : targets) {
        auto applied = world.With<BlackboardComponent>(
            otherHandle, [&](BlackboardComponent& other) noexcept -> Result<void> {
                if (!ShouldSyncWithBlackboard(other)) {
                    return Result<void>::Success();
                }

                const BlackboardKey otherKey = other.KeyId(keyName);
                if (otherKey == InvalidBlackboardKey) {
                    return Result<void>::Success();
                }

                if (!other.IsKeyOfKind(otherKey, kind) ||
                    other.KeyStructType(otherKey) != structType) {
                    // UE는 check()다. 사슬이 다른 에셋끼리 같은 이름 다른 종류(Struct는 다른
                    // struct 형식) key를 가진 경우다.
                    Log::Warning(
                        LogBlackboard,
                        "Synchronized blackboard key has a different kind in asset {Asset}",
                        other.layout_->AssetName());
                    return Result<void>::Success();
                }

                const BlackboardKeyType& otherType = *other.layout_->KeyType(otherKey);
                bool changed = false;
                auto assigned = blackboard::AssignValue(otherType, other.ValuePointer(otherKey),
                                                        source, other.Context(), changed);
                if (!assigned) {
                    return assigned;
                }

                // UE는 바뀜 판정 없이 통지한다.
                other.NotifyObservers(otherKey);
                return Result<void>::Success();
            });
        if (!applied) {
            Log::Error(LogBlackboard, "Synchronized blackboard key can't be propagated ({Code})",
                       ErrorCodeName(applied.Error()));
            if (failure == ErrorCode::None) {
                failure = applied.Error();
            }
        }
    }

    return failure == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failure);
}

Result<void> BlackboardComponent::SetValueAsBool(BlackboardKey key, bool value) noexcept {
    return SetValue(key, BlackboardKeyKind::Bool, &value);
}

Result<void> BlackboardComponent::SetValueAsBool(Name name, bool value) noexcept {
    return SetValueByName(name, BlackboardKeyKind::Bool, &value);
}

Result<void> BlackboardComponent::SetValueAsInt(BlackboardKey key, int32 value) noexcept {
    return SetValue(key, BlackboardKeyKind::Int, &value);
}

Result<void> BlackboardComponent::SetValueAsInt(Name name, int32 value) noexcept {
    return SetValueByName(name, BlackboardKeyKind::Int, &value);
}

Result<void> BlackboardComponent::SetValueAsFloat(BlackboardKey key, float value) noexcept {
    return SetValue(key, BlackboardKeyKind::Float, &value);
}

Result<void> BlackboardComponent::SetValueAsFloat(Name name, float value) noexcept {
    return SetValueByName(name, BlackboardKeyKind::Float, &value);
}

Result<void> BlackboardComponent::SetValueAsEnum(BlackboardKey key, uint8 value) noexcept {
    return SetValue(key, BlackboardKeyKind::Enum, &value);
}

Result<void> BlackboardComponent::SetValueAsEnum(Name name, uint8 value) noexcept {
    return SetValueByName(name, BlackboardKeyKind::Enum, &value);
}

Result<void> BlackboardComponent::SetValueAsName(BlackboardKey key, Name value) noexcept {
    return SetValue(key, BlackboardKeyKind::Name, &value);
}

Result<void> BlackboardComponent::SetValueAsName(Name name, Name value) noexcept {
    return SetValueByName(name, BlackboardKeyKind::Name, &value);
}

Result<void> BlackboardComponent::SetValueAsString(BlackboardKey key, StringView value) noexcept {
    return SetValue(key, BlackboardKeyKind::String, &value);
}

Result<void> BlackboardComponent::SetValueAsString(Name name, StringView value) noexcept {
    return SetValueByName(name, BlackboardKeyKind::String, &value);
}

Result<void> BlackboardComponent::SetValueAsVector(BlackboardKey key, const Vec3d& value) noexcept {
    return SetValue(key, BlackboardKeyKind::Vector, &value);
}

Result<void> BlackboardComponent::SetValueAsVector(Name name, const Vec3d& value) noexcept {
    return SetValueByName(name, BlackboardKeyKind::Vector, &value);
}

Result<void> BlackboardComponent::SetValueAsRotator(BlackboardKey key,
                                                    const Rotator<double>& value) noexcept {
    return SetValue(key, BlackboardKeyKind::Rotator, &value);
}

Result<void> BlackboardComponent::SetValueAsRotator(Name name,
                                                    const Rotator<double>& value) noexcept {
    return SetValueByName(name, BlackboardKeyKind::Rotator, &value);
}

Result<void> BlackboardComponent::SetValueAsObject(BlackboardKey key, ObjectHandle value) noexcept {
    return SetValue(key, BlackboardKeyKind::Object, &value);
}

Result<void> BlackboardComponent::SetValueAsObject(Name name, ObjectHandle value) noexcept {
    return SetValueByName(name, BlackboardKeyKind::Object, &value);
}

Result<void> BlackboardComponent::SetValueAsClass(BlackboardKey key, const Guid& value) noexcept {
    return SetValue(key, BlackboardKeyKind::Class, &value);
}

Result<void> BlackboardComponent::SetValueAsClass(Name name, const Guid& value) noexcept {
    return SetValueByName(name, BlackboardKeyKind::Class, &value);
}

Result<void> BlackboardComponent::SetValueAsStruct(BlackboardKey key, const TypeId& structType,
                                                   const void* value) noexcept {
    return SetValue(key, BlackboardKeyKind::Struct, value, structType);
}

Result<void> BlackboardComponent::SetValueAsStruct(Name name, const TypeId& structType,
                                                   const void* value) noexcept {
    return SetValue(KeyId(name), BlackboardKeyKind::Struct, value, structType);
}

bool BlackboardComponent::IsVectorValueSet(BlackboardKey key) const noexcept {
    const void* value = TypedValue(key, BlackboardKeyKind::Vector);
    return value && IsValidAiLocation(*static_cast<const Vec3d*>(value));
}

bool BlackboardComponent::IsVectorValueSet(Name name) const noexcept {
    return IsVectorValueSet(KeyId(name));
}

bool BlackboardComponent::GetLocationFromEntry(BlackboardKey key, Vec3d& out) const noexcept {
    const BlackboardKeyType* type = KeyType(key);
    if (!type) {
        return false;
    }

    if (type->kind == BlackboardKeyKind::Vector) {
        const Vec3d value = *static_cast<const Vec3d*>(ValuePointer(key));
        if (!IsValidAiLocation(value)) {
            return false;
        }

        out = value;
        return true;
    }

    if (type->kind != BlackboardKeyKind::Object) {
        return false;
    }

    const ObjectHandle object = GetValueAsObject(key);
    if (object.IsNull()) {
        return false;
    }

    auto location =
        GetWorld().With<Actor>(object, [](Actor& actor) noexcept { return actor.ActorLocation(); });
    if (!location) {
        return false;
    }

    out = location.Value();
    return true;
}

bool BlackboardComponent::GetRotationFromEntry(BlackboardKey key,
                                               Rotator<double>& out) const noexcept {
    const BlackboardKeyType* type = KeyType(key);
    if (!type) {
        return false;
    }

    if (type->kind == BlackboardKeyKind::Rotator) {
        const Rotator<double> value = *static_cast<const Rotator<double>*>(ValuePointer(key));
        if (!IsValidAiRotation(value)) {
            return false;
        }

        out = value;
        return true;
    }

    if (type->kind != BlackboardKeyKind::Object) {
        return false;
    }

    const ObjectHandle object = GetValueAsObject(key);
    if (object.IsNull()) {
        return false;
    }

    World& world = GetWorld();
    auto isActor = world.Resolve<Actor>(object);
    if (!isActor) {
        return false;
    }

    out = BlackboardActorRotation(world, object);
    return true;
}

void BlackboardComponent::ClearValue(BlackboardKey key) noexcept {
    if (!layout_ || !layout_->IsValidKey(key)) {
        return;
    }

    const BlackboardKeyType& type = *layout_->KeyType(key);
    const blackboard::ValueContext context = Context();
    if (blackboard::IsEmptyValue(type, ValuePointer(key), context)) {
        return;
    }

    if (auto cleared = blackboard::ClearValue(type, ValuePointer(key), context); !cleared) {
        // Struct 기본값 복사의 할당 실패다(값 그대로 — ClearValue는 반환이 없다, 2.11.1절).
        Log::Error(LogBlackboard, "Blackboard key value can't be cleared ({Code})",
                   ErrorCodeName(cleared.Error()));
        return;
    }

    const BlackboardLayout* notified = layout_.Get();
    NotifyObservers(key);
    if (layout_.Get() != notified) {
        Log::Info(LogBlackboard,
                  "Synchronized blackboard key was not propagated: an observer reinitialized the "
                  "blackboard");
        return;
    }

    if (layout_ && layout_->HasSynchronizedKeys() && layout_->IsKeyInstanceSynced(key)) {
        // UE ClearValue: 지운 자기 값을 상대에 복사한다(상대 규칙으로 지우지 않는다).
        (void)PropagateSyncedValue(key);
    }
}

void BlackboardComponent::ClearValue(Name name) noexcept {
    ClearValue(KeyId(name));
}

Result<bool> BlackboardComponent::CopyKeyValue(BlackboardKey source,
                                               BlackboardKey destination) noexcept {
    if (!layout_ || !layout_->IsValidKey(source) || !layout_->IsValidKey(destination)) {
        return Result<bool>::Success(false);
    }

    const BlackboardKeyType& type = *layout_->KeyType(destination);
    const BlackboardKeyKind kind = layout_->KeyType(source)->kind;
    // Struct는 같은 struct 형식이어야 한다(UE CopyValues — 빈 key는 복사할 것이 없다).
    if (type.kind != kind || type.StructType() != layout_->KeyType(source)->StructType() ||
        (kind == BlackboardKeyKind::Struct && type.StructType() == TypeId{})) {
        return Result<bool>::Success(false);
    }

    const void* from = ValuePointer(source);
    StringView text;
    if (kind == BlackboardKeyKind::String) {
        text = static_cast<const String*>(from)->View();
        from = &text;
    }

    bool changed = false;
    auto copied =
        blackboard::AssignValue(type, ValuePointer(destination), from, Context(), changed);
    if (!copied) {
        return Result<bool>::Failure(copied.Error());
    }

    return Result<bool>::Success(true);
}

BlackboardCompare BlackboardComponent::CompareKeyValues(BlackboardKey keyA,
                                                        BlackboardKey keyB) const noexcept {
    if (!layout_ || !layout_->IsValidKey(keyA) || !layout_->IsValidKey(keyB)) {
        return BlackboardCompare::NotEqual;
    }

    const BlackboardKeyType& type = *layout_->KeyType(keyA);
    const BlackboardKeyType& other = *layout_->KeyType(keyB);
    if (other.kind != type.kind || other.StructType() != type.StructType()) {
        return BlackboardCompare::NotEqual;
    }

    return blackboard::CompareValues(type, ValuePointer(keyA), ValuePointer(keyB), Context());
}

// --- 시험 ---

bool BlackboardComponent::TestBasicOperation(BlackboardKey key,
                                             BasicKeyOperation operation) const noexcept {
    const BlackboardKeyType* type = KeyType(key);
    if (!type || blackboard::TestOperation(type->kind) != BlackboardKeyOperation::Basic) {
        return false;
    }

    return blackboard::TestBasic(*type, ValuePointer(key), operation, Context());
}

bool BlackboardComponent::TestArithmeticOperation(BlackboardKey key,
                                                  ArithmeticKeyOperation operation, int32 intValue,
                                                  float floatValue) const noexcept {
    const BlackboardKeyType* type = KeyType(key);
    if (!type) {
        return false;
    }

    return blackboard::TestArithmetic(type->kind, ValuePointer(key), operation, intValue,
                                      floatValue);
}

bool BlackboardComponent::TestTextOperation(BlackboardKey key, TextKeyOperation operation,
                                            StringView text) const noexcept {
    const BlackboardKeyType* type = KeyType(key);
    if (!type) {
        return false;
    }

    return blackboard::TestText(type->kind, ValuePointer(key), operation, text, Context());
}

BlackboardKeyOperation BlackboardComponent::KeyTestOperation(BlackboardKey key) const noexcept {
    const BlackboardKeyType* type = KeyType(key);
    return type ? blackboard::TestOperation(type->kind) : BlackboardKeyOperation::Basic;
}

Result<void> BlackboardComponent::DescribeArithmeticParam(BlackboardKey key, int32 intValue,
                                                          float floatValue,
                                                          String& out) const noexcept {
    const BlackboardKeyType* type = KeyType(key);
    if (!type) {
        return Result<void>::Success();
    }

    return blackboard::AppendArithmeticParamDescription(*type, intValue, floatValue, Context(),
                                                        out);
}

// --- 관찰자 ---

Result<BlackboardObserverHandle>
BlackboardComponent::RegisterObserver(BlackboardKey key, const void* owner,
                                      BlackboardObserver observer) noexcept {
    using Output = Result<BlackboardObserverHandle>;
    if (!IsValidKey(key)) {
        return Output::Failure(ErrorCode::NotFound);
    }

    if (!observer.IsBound()) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<ObserverEntry>::TryMake(*allocator_, Move(observer));
    if (!made) {
        return Output::Failure(made.Error());
    }

    ObserverEntry& entry = *made.Value();
    entry.owner = owner;
    entry.key = key;
    entry.handle = nextObserverHandle_++;
    auto pushed = observers_.TryPushBack(Move(made.Value()));
    if (!pushed) {
        return Output::Failure(pushed.Error());
    }

    return Output::Success(entry.handle);
}

void BlackboardComponent::UnregisterObserver(BlackboardKey key,
                                             BlackboardObserverHandle handle) noexcept {
    for (usize index = 0; index < observers_.Size(); ++index) {
        ObserverEntry& entry = *observers_[index];
        if (entry.removed || entry.key != key || entry.handle != handle) {
            continue;
        }

        if (notifyDepth_ == 0) {
            (void)observers_.TryRemoveAt(index);
        } else {
            entry.removed = true;
            pendingRemoval_ = true;
        }

        return;
    }
}

void BlackboardComponent::UnregisterObserversFrom(const void* owner) noexcept {
    for (usize index = 0; index < observers_.Size();) {
        ObserverEntry& entry = *observers_[index];
        if (entry.removed || entry.owner != owner) {
            ++index;
            continue;
        }

        if (notifyDepth_ == 0) {
            (void)observers_.TryRemoveAt(index);
        } else {
            entry.removed = true;
            pendingRemoval_ = true;
            ++index;
        }
    }
}

void BlackboardComponent::PauseObserverNotifications() noexcept {
    paused_ = true;
}

void BlackboardComponent::ResumeObserverNotifications(bool sendQueued) noexcept {
    paused_ = false;
    Array<BlackboardKey> queued(Move(queuedUpdates_));
    queuedUpdates_ = Array<BlackboardKey>(*allocator_);
    if (!sendQueued) {
        return;
    }

    for (const BlackboardKey key : queued) {
        NotifyObservers(key);
    }
}

bool BlackboardComponent::HasObserverFor(BlackboardKey key) const noexcept {
    for (const UniquePtr<ObserverEntry>& entry : observers_) {
        if (!entry->removed && entry->key == key) {
            return true;
        }
    }

    return false;
}

void BlackboardComponent::NotifyObservers(BlackboardKey key) noexcept {
    if (!HasObserverFor(key)) {
        return;
    }

    if (paused_) {
        for (const BlackboardKey queued : queuedUpdates_) {
            if (queued == key) {
                return;
            }
        }

        auto pushed = queuedUpdates_.TryPushBack(key);
        if (!pushed) {
            Log::Error(LogBlackboard,
                       "Blackboard key notification can't be queued while paused ({Code})",
                       ErrorCodeName(pushed.Error()));
        }

        return;
    }

    ++notifyDepth_;
    // 통지 중 더한 관찰자는 이번 통지에서 부르지 않는다(시작 때 수까지만 본다).
    const usize count = observers_.Size();
    for (usize index = 0; index < count && index < observers_.Size(); ++index) {
        ObserverEntry& entry = *observers_[index];
        if (entry.removed || entry.key != key) {
            continue;
        }

        if (!entry.observer.IsBound()) {
            // 약한 대상이 사라졌다(등록을 푼다).
            entry.removed = true;
            pendingRemoval_ = true;
            continue;
        }

        const BlackboardNotificationResult result = entry.observer.Execute(*this, key);
        if (result == BlackboardNotificationResult::RemoveObserver) {
            entry.removed = true;
            pendingRemoval_ = true;
        }
    }

    --notifyDepth_;
    if (notifyDepth_ == 0 && pendingRemoval_) {
        SweepRemovedObservers();
    }
}

void BlackboardComponent::SweepRemovedObservers() noexcept {
    pendingRemoval_ = false;
    for (usize index = 0; index < observers_.Size();) {
        if (observers_[index]->removed) {
            (void)observers_.TryRemoveAt(index);
        } else {
            ++index;
        }
    }
}

// --- 동기 ---

bool BlackboardComponent::ShouldSyncWithBlackboard(
    const BlackboardComponent& other) const noexcept {
    if (&other == this || !HasWorld()) {
        return false;
    }

    World& world = GetWorld();
    return BlackboardBrainAllowsSync(world, brain_, other) ||
           BlackboardBrainAllowsSync(world, other.brain_, *this);
}

// --- 설명 ---

Result<void> BlackboardComponent::DescribeKeyValue(BlackboardKey key, BlackboardDescription mode,
                                                   String& out) const noexcept {
    const BlackboardKeyType* type = KeyType(key);
    if (!type) {
        return Result<void>::Success();
    }

    const usize before = out.ByteCount();
    const blackboard::ValueContext context = Context();
    auto written = [&]() noexcept -> Result<void> {
        if (mode != BlackboardDescription::OnlyValue) {
            auto named = blackboard::AppendNameText(context.names, layout_->KeyName(key), out);
            if (!named) {
                return named;
            }

            if (mode != BlackboardDescription::KeyWithValue) {
                auto kind = out.TryAppend(" [");
                if (kind) {
                    kind = out.TryAppend(blackboard::KindName(type->kind));
                }

                if (kind) {
                    kind = out.TryAppend("]");
                }

                if (!kind) {
                    return kind;
                }
            }

            auto separator = out.TryAppend(": ");
            if (!separator) {
                return separator;
            }
        }

        return blackboard::AppendValueDescription(*type, ValuePointer(key), context, out);
    }();
    if (!written) {
        // 붙이던 내용을 되돌린다(out은 그대로).
        auto kept = out.TryLeftBytes(before);
        if (kept) {
            String restored(out.GetAllocator());
            if (restored.TryAssign(kept.Value())) {
                out = Move(restored);
            }
        }
    }

    return written;
}

Result<void> BlackboardComponent::DebugInfoString(BlackboardDescription mode,
                                                  String& out) const noexcept {
    const blackboard::ValueContext context = Context();
    auto header = out.TryAppend("Blackboard (asset: ");
    if (header) {
        header = out.TryAppend(layout_ ? layout_->AssetName() : StringView("None"));
    }

    if (header) {
        header = out.TryAppend(")\n");
    }

    if (!header || !layout_) {
        return header;
    }

    // key 줄을 만들어 대소문자 무시 정렬한다(UE KeyDesc.Sort()).
    Array<String> lines(*allocator_);
    auto reserved = lines.TryReserve(layout_->NumKeys());
    if (!reserved) {
        return reserved;
    }

    for (BlackboardKey key = 0; key < layout_->NumKeys(); ++key) {
        auto added = lines.TryEmplaceBack(*allocator_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        auto described = DescribeKeyValue(key, mode, *added.Value());
        if (!described) {
            return described;
        }
    }

    for (usize index = 1; index < lines.Size(); ++index) {
        for (usize position = index;
             position > 0 &&
             BlackboardTextLessIgnoringCase(lines[position].View(), lines[position - 1].View());
             --position) {
            String moved = Move(lines[position]);
            lines[position] = Move(lines[position - 1]);
            lines[position - 1] = Move(moved);
        }
    }

    for (const String& line : lines) {
        auto appended = out.TryAppend("  ");
        if (appended) {
            appended = out.TryAppend(line.View());
        }

        if (appended) {
            appended = out.TryAppend("\n");
        }

        if (!appended) {
            return appended;
        }
    }

    if (mode != BlackboardDescription::Full) {
        return Result<void>::Success();
    }

    auto observed = out.TryAppend("Observed Keys:\n");
    if (!observed) {
        return observed;
    }

    bool any = false;
    for (usize index = 0; index < observers_.Size(); ++index) {
        const ObserverEntry& entry = *observers_[index];
        if (entry.removed) {
            continue;
        }

        bool listed = false;
        for (usize earlier = 0; earlier < index && !listed; ++earlier) {
            listed = !observers_[earlier]->removed && observers_[earlier]->key == entry.key;
        }

        if (listed || !layout_->IsValidKey(entry.key)) {
            continue;
        }

        any = true;
        auto line = out.TryAppend("  ");
        if (line) {
            line = blackboard::AppendNameText(context.names, layout_->KeyName(entry.key), out);
        }

        if (line) {
            line = out.TryAppend("\n");
        }

        if (!line) {
            return line;
        }
    }

    return any ? Result<void>::Success() : out.TryAppend("  NONE\n");
}

} // namespace rocks
