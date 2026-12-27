#include <ContentHashing/DeriveGuid.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::LevelInstanceSubsystem)

namespace rocks {

namespace {

constexpr LogCategory LogLevelInstance{"LevelAssets"};
// 읽은 뒤 root가 이만큼 넘게 움직이면 알린다.
constexpr double MovedRootCentimeters = 1.0;
constexpr double MovedRootRadians = math::DegreesToRadians(0.1);

// 처리 차례에 읽은 Actor 값이다(World::With 밖으로 복사한다).
struct InstanceRequest {
    explicit InstanceRequest(Allocator& allocator) noexcept : level(allocator) {
    }

    SoftObjectRef<LevelAsset> level;
    LevelInstanceSource source;
    ObjectHandle root{};
};

// Actor root의 그 순간 월드 Transform이다(성분별 — shear가 있는 부모 사슬에서도 실패하지 않는다,
// UE GetActorTransform). root가 없으면 항등이다(UE와 같다). root를 읽지 못하면 그 오류다.
Result<Transform> RootWorldTransform(World& world, ObjectHandle root) noexcept {
    if (root.IsNull()) {
        return Result<Transform>::Success(Transform{});
    }

    return world.With<SceneComponent>(root, [](SceneComponent& scene) noexcept {
        Transform value;
        value.rotation = scene.WorldQuaternion();
        value.translation = scene.WorldLocation();
        value.scale = scene.WorldScale3D();
        return value;
    });
}

} // namespace

LevelInstanceSubsystem::Entry::Entry(Allocator& allocator) noexcept : lineage(allocator) {
}

LevelInstanceSubsystem::LevelInstanceSubsystem(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator), snapshot_(allocator), leaving_(allocator) {
}

LevelInstanceSubsystem::~LevelInstanceSubsystem() = default;

Guid LevelInstanceSubsystem::DeriveLevelInstanceGuid(const Guid& entity) noexcept {
    const GuidByteArray entityBytes = GuidBytes(entity);
    const Span<const uint8> parts[] = {entityBytes.View()};
    return DeriveGuid(StringView(LevelInstanceDomain), Span<const Span<const uint8>>(parts));
}

WorldSubsystemType LevelInstanceSubsystem::Type() noexcept {
    static const SubsystemKey dependencies[] = {SubsystemKeyOf<LevelLoader>()};
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<LevelInstanceSubsystem>();
    type.name = "LevelInstance";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<LevelInstanceSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };

    type.dependencies = Span<const SubsystemKey>(dependencies);
    // 게임 World 전용이다 — 편집 World의 레벨 인스턴스 표시는 Strata 몫이다(16.42.3절 I6).
    type.shouldCreate = &WorldSubsystemGameOnly;
    return type;
}

Result<void> LevelInstanceSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    loader_ = world.GetSubsystem<LevelLoader>();
    if (auto added = world.AddLevelListener(&LevelInstanceSubsystem::OnLevelChanged, this);
        !added) {
        return added;
    }

    if (auto added = world.AddLevelReloader(&LevelInstanceSubsystem::OnReload, this); !added) {
        // 실패한 Subsystem은 Deinitialize 없이 사라진다.
        (void)world.RemoveLevelListener(&LevelInstanceSubsystem::OnLevelChanged, this);
        return added;
    }

    if (auto added = world.AddLoadQuery(&LevelInstanceSubsystem::IsLoadSettled, this); !added) {
        (void)world.RemoveLevelReloader(&LevelInstanceSubsystem::OnReload, this);
        (void)world.RemoveLevelListener(&LevelInstanceSubsystem::OnLevelChanged, this);
        return added;
    }

    listening_ = true;
    return Result<void>::Success();
}

void LevelInstanceSubsystem::Deinitialize(World& world) noexcept {
    // callback이 쥔 this가 사라지기 전에 대기 티켓을 모두 놓는다(I10 — 늦은 해제도 무동작이다).
    // 편입한 Level은 내리지 않는다(LoadedLevel 계약 — World 종료가 정리한다).
    for (Entry& entry : entries_) {
        entry.ticket.Release();
    }

    entries_.Clear();
    snapshot_.Clear();
    if (listening_) {
        (void)world.RemoveLoadQuery(&LevelInstanceSubsystem::IsLoadSettled, this);
        (void)world.RemoveLevelReloader(&LevelInstanceSubsystem::OnReload, this);
        (void)world.RemoveLevelListener(&LevelInstanceSubsystem::OnLevelChanged, this);
        listening_ = false;
    }

    loader_ = nullptr;
    world_ = nullptr;
}

void LevelInstanceSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    (void)world;
    (void)context;
    Advance();
}

void LevelInstanceSubsystem::Advance() noexcept {
    if (world_ == nullptr) {
        return;
    }

    // 내리기 먼저, 읽기 나중이다(UE UpdateStreamingState — 16.42.3절 I2).
    ProcessUnloads();
    ProcessLoads();
    CheckNextRoot();
}

void LevelInstanceSubsystem::Register(ObjectHandle actor) noexcept {
    if (world_ == nullptr || actor.IsNull()) {
        return;
    }

    // 해제 hook은 Actor 파괴에서만 오고 파괴된 Actor의 handle은 다시 등록되지 않으므로, 이미 있는
    // 항목은 그대로 둔다(재등록 — UE RerunConstructionScripts 대응이 생기면 내린 뒤 다시 읽기를
    // 더한다. 같은 Actor는 levelInstanceGuid가 같아 옛 Level 정리 전 편입은 AlreadyExists다).
    if (FindEntry(actor) != Array<Entry>::NotFound) {
        return;
    }

    Entry entry(*allocator_);
    entry.actor = actor;
    entry.pendingLoad = true;
    if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
        Log::Error(LogLevelInstance,
                   "Level instance {Actor} could not be queued for loading: {Error}",
                   world_->GetEntityId(actor), ErrorCodeName(pushed.Error()));
    }
}

void LevelInstanceSubsystem::Unregister(ObjectHandle actor) noexcept {
    if (world_ == nullptr) {
        return;
    }

    if (const usize index = FindEntry(actor); index != Array<Entry>::NotFound) {
        entries_[index].pendingUnload = true;
        entries_[index].pendingLoad = false;
    }
}

void LevelInstanceSubsystem::OnSourceReceived(ObjectHandle actor) noexcept {
    const usize index = FindEntry(actor);
    if (index == Array<Entry>::NotFound) {
        return;
    }

    Entry& entry = entries_[index];
    // 레벨에 놓인 것은 자기 값을 쓴다. 줄에 있는 것은 처리할 때 마지막 값을 읽는다.
    if (entry.pendingUnload || entry.pendingLoad || UsesOwnValues(actor)) {
        return;
    }

    if (entry.state == LevelInstanceState::Loaded) {
        entry.pendingReload = true;
        entry.sourceChanged = true;
        return;
    }

    entry.ticket.Release();
    entry.state = LevelInstanceState::None;
    entry.pendingReload = false;
    entry.pendingLoad = true;
}

LevelInstanceState LevelInstanceSubsystem::GetState(ObjectHandle actor) const noexcept {
    const usize index = FindEntry(actor);
    return index == Array<Entry>::NotFound ? LevelInstanceState::None : entries_[index].state;
}

ObjectHandle LevelInstanceSubsystem::GetLoadedLevel(ObjectHandle actor) const noexcept {
    const usize index = FindEntry(actor);
    if (index == Array<Entry>::NotFound || entries_[index].state != LevelInstanceState::Loaded) {
        return ObjectHandle{};
    }

    return entries_[index].loaded.Level();
}

ObjectHandle LevelInstanceSubsystem::GetOwner(ObjectHandle level) const noexcept {
    const usize index = FindEntryByLevel(level);
    return index == Array<Entry>::NotFound ? ObjectHandle{} : entries_[index].actor;
}

void LevelInstanceSubsystem::OnLevelChanged(void* owner, World& world, ObjectHandle level,
                                            LevelChange change) noexcept {
    (void)world;
    if (change != LevelChange::Removing) {
        return;
    }

    // 다른 경로(UnloadLevel 직접 호출·Level 파괴)로 지워지는 Level의 항목을 비운다(I10). 이
    // Subsystem이 내릴 때는 LoadedLevel을 먼저 꺼내므로 여기서 보지 않는다.
    auto& self = *static_cast<LevelInstanceSubsystem*>(owner);
    const usize index = self.FindEntryByLevel(level);
    if (index == Array<Entry>::NotFound) {
        return;
    }

    Entry& entry = self.entries_[index];
    entry.loaded = LoadedLevel{};
    entry.state = LevelInstanceState::None;
    entry.pendingReload = false;
    // 서버의 새 값이 와 있었으면 그 값으로 읽는다.
    entry.pendingLoad = entry.sourceChanged;
    entry.sourceChanged = false;
    self.WriteSource(entry.actor, LevelInstanceSource{});
}

bool LevelInstanceSubsystem::IsLoadSettled(void* owner, World&,
                                           StringBuilderBase* waiting) noexcept {
    // 읽은 레벨 안의 인스턴스는 편입하는 동안 줄에 들어온다.
    uint32 count = 0;
    for (const Entry& entry : static_cast<const LevelInstanceSubsystem*>(owner)->entries_) {
        count += entry.pendingLoad || entry.pendingUnload || entry.pendingReload ||
                         entry.state == LevelInstanceState::Loading
                     ? 1
                     : 0;
    }

    if (count != 0 && waiting != nullptr) {
        waiting->AppendFormat("{} level {}", count,
                              StringView(count == 1 ? "instance" : "instances"));
    }

    return count == 0;
}

bool LevelInstanceSubsystem::OnReload(void* owner, World& world, ObjectHandle level) noexcept {
    auto& self = *static_cast<LevelInstanceSubsystem*>(owner);
    usize index = self.FindEntryByLevel(level);
    if (index == Array<Entry>::NotFound) {
        // 편입하는 도중의 부탁이다. 아직 결과를 받지 않아 인스턴스 Guid로 찾는다. 다 읽은 뒤에
        // 한다.
        index = self.FindEntryLoading(world.GetLevelInstanceGuid(level));
    }

    if (index == Array<Entry>::NotFound) {
        return false;
    }

    self.entries_[index].pendingReload = true;
    return true;
}

bool LevelInstanceSubsystem::UsesOwnValues(ObjectHandle actor) const noexcept {
    if (!world_->IsActorFromLevel(actor)) {
        return false;
    }

    // key가 없는 Level의 Actor는 실행 중에 만든 것처럼 복제한다.
    auto level = world_->GetActorLevel(actor);
    return level && world_->GetLevelNetKey(level.Value()) != Guid{};
}

void LevelInstanceSubsystem::WriteSource(ObjectHandle actor,
                                         const LevelInstanceSource& source) noexcept {
    if (!world_->HasAuthority() || UsesOwnValues(actor)) {
        return;
    }

    // Actor가 없어지는 중이면 알릴 것도 없다.
    (void)world_->With<LevelInstanceActor>(
        actor, [&](LevelInstanceActor& instance) noexcept { instance.SetSource(source); });
}

usize LevelInstanceSubsystem::FindEntry(ObjectHandle actor) const noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].actor == actor) {
            return index;
        }
    }

    return Array<Entry>::NotFound;
}

usize LevelInstanceSubsystem::FindEntryByLevel(ObjectHandle level) const noexcept {
    if (level.IsNull()) {
        return Array<Entry>::NotFound;
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        const Entry& entry = entries_[index];
        if (entry.state == LevelInstanceState::Loaded && entry.loaded.Level() == level) {
            return index;
        }
    }

    return Array<Entry>::NotFound;
}

usize LevelInstanceSubsystem::FindEntryLoading(const Result<Guid>& instance) const noexcept {
    if (!instance || instance.Value() == Guid{}) {
        return Array<Entry>::NotFound;
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        const Entry& entry = entries_[index];
        if (entry.state == LevelInstanceState::Loading &&
            entry.source.instance == instance.Value()) {
            return index;
        }
    }

    return Array<Entry>::NotFound;
}

bool LevelInstanceSubsystem::IsHeldByLeavingActor(ObjectHandle actor,
                                                  const Guid& instance) const noexcept {
    for (const Entry& entry : entries_) {
        const bool holds =
            entry.state == LevelInstanceState::Loading || entry.state == LevelInstanceState::Loaded;
        if (holds && entry.actor != actor && entry.source.instance == instance &&
            world_->IsPendingDestroy(entry.actor)) {
            return true;
        }
    }

    return false;
}

void LevelInstanceSubsystem::ProcessUnloads() noexcept {
    usize index = 0;
    while (index < entries_.Size()) {
        Entry& entry = entries_[index];
        if (!entry.pendingUnload) {
            // 읽는 중이면 다 읽은 뒤에 한다.
            if (entry.pendingReload && entry.state == LevelInstanceState::Loaded) {
                UnloadForReload(index);
            }

            ++index;
            continue;
        }

        // 대기 중이면 티켓을 놓아 취소한다(callback이 오지 않는다 — I4).
        entry.ticket.Release();
        LoadedLevel loaded = Move(entry.loaded);
        entry.loaded = LoadedLevel{};
        const ObjectHandle actor = entry.actor;
        // 바뀐 자리의 원소를 다시 보도록 index를 올리지 않는다.
        (void)entries_.TryRemoveAtSwap(index);

        // 항목을 먼저 비운 뒤 내린다 — Removing listener가 이 항목을 보지 않는다(I10).
        // DestroyLevel은 Actor 파괴를 줄에 넣을 뿐이라 안쪽 인스턴스의 정리 hook은 이 반복 밖에서
        // 온다.
        if (loaded.IsValid() && loader_ != nullptr) {
            const AssetId asset = loaded.Asset();
            if (auto unloaded = loader_->UnloadLevel(Move(loaded)); !unloaded) {
                Log::Error(LogLevelInstance,
                           "Level instance {Actor} could not unload level {Level}: {Error}",
                           world_->GetEntityId(actor), asset.value,
                           ErrorCodeName(unloaded.Error()));
            }
        }
    }
}

void LevelInstanceSubsystem::UnloadForReload(usize index) noexcept {
    Entry& entry = entries_[index];
    const ObjectHandle actor = entry.actor;
    LoadedLevel loaded = Move(entry.loaded);
    entry.loaded = LoadedLevel{};
    entry.state = LevelInstanceState::None;
    entry.pendingReload = false;
    entry.sourceChanged = false;
    entry.pendingLoad = true;
    const AssetId asset = loaded.Asset();
    // 새로 읽을 때까지 서버에는 이 레벨이 없다.
    WriteSource(actor, LevelInstanceSource{});
    auto unloaded = loader_->UnloadLevel(Move(loaded));
    // 이미 없는 Level이면 내릴 것이 없다.
    if (unloaded || unloaded.Error() == ErrorCode::StaleHandle) {
        return;
    }

    Log::Error(LogLevelInstance,
               "Level instance {Actor} could not unload level {Level} to load it again: {Error}",
               world_->GetEntityId(actor), asset.value, ErrorCodeName(unloaded.Error()));
    if (const usize after = FindEntry(actor); after != Array<Entry>::NotFound) {
        entries_[after].pendingLoad = false;
        Fail(actor);
    }
}

Result<void> LevelInstanceSubsystem::CollectLeaving() noexcept {
    leaving_.Clear();
    Result<void> collected = Result<void>::Success();
    world_->ForEachLevel([&](ObjectHandle level) noexcept {
        const auto pending = world_->IsLevelPendingDestroy(level);
        const auto instance = world_->GetLevelInstanceGuid(level);
        if (collected && pending && pending.Value() && instance && instance.Value() != Guid{}) {
            collected = leaving_.TryPushBack(instance.Value());
        }
    });
    return collected;
}

void LevelInstanceSubsystem::ProcessLoads() noexcept {
    snapshot_.Clear();
    for (const Entry& entry : entries_) {
        if (entry.pendingLoad && !entry.pendingUnload) {
            if (auto pushed = snapshot_.TryPushBack(entry.actor); !pushed) {
                Log::Error(LogLevelInstance,
                           "Level instance loads could not be processed this frame: {Error}",
                           ErrorCodeName(pushed.Error()));
                return;
            }
        }
    }

    if (snapshot_.IsEmpty()) {
        return;
    }

    if (auto collected = CollectLeaving(); !collected) {
        Log::Error(LogLevelInstance,
                   "Level instance loads could not be processed this frame: {Error}",
                   ErrorCodeName(collected.Error()));
        return;
    }

    for (const ObjectHandle actor : snapshot_) {
        const usize index = FindEntry(actor);
        if (index == Array<Entry>::NotFound || !entries_[index].pendingLoad ||
            entries_[index].pendingUnload) {
            continue;
        }

        entries_[index].pendingLoad = false;
        StartLoad(actor);
    }

    snapshot_.Clear();
}

void LevelInstanceSubsystem::StartLoad(ObjectHandle actor) noexcept {
    World& world = *world_;
    const Guid entity = world.GetEntityId(actor);
    // 실행 중에 생긴 Actor의 Entity ID는 서버와 다르다. 서버가 쓴 값으로 읽는다.
    const bool fromServer = world.IsActorReceived(actor) && !UsesOwnValues(actor);
    InstanceRequest request(*allocator_);
    auto read = world.With<LevelInstanceActor>(
        actor, [&](LevelInstanceActor& instance) noexcept -> Result<void> {
            request.root = instance.RootComponent();
            if (!fromServer) {
                return request.level.TryAssign(instance.level);
            }

            request.source = instance.Source();
            // 서버에 올라온 레벨이 아직 없으면 빈 참조로 남는다.
            return request.source.instance == Guid{}
                       ? Result<void>::Success()
                       : request.level.TryAssign(request.source.level, StringView());
        });
    if (!read) {
        Log::Error(LogLevelInstance,
                   "Level instance {Actor} could not be read for loading: {Error}", entity,
                   ErrorCodeName(read.Error()));
        Fail(actor);
        return;
    }

    // 레벨이 비면 읽지 않는다(I1). 서버의 값이 오면 OnSourceReceived가 다시 줄에 넣는다.
    if (request.level.IsNull()) {
        return;
    }

    if (loader_ == nullptr) {
        Log::Error(LogLevelInstance,
                   "Level instance {Actor} cannot load level {Level}: the world has no LevelLoader",
                   entity, request.level.asset.value);
        Fail(actor);
        return;
    }

    // 인스턴스 Guid(I3): World 안 Entity ID로 유도한다. 레벨 본문 Actor의 값은 바깥 인스턴스
    // Guid로 유도되어 중첩도 결정적이고, 런타임 spawn Actor는 spawn이 무작위 Entity ID를 주므로
    // 인스턴스마다 다르다. 장부의 Actor는 Entity ID가 비지 않는다(With가 이미 Actor를 찾았다).
    if (entity == Guid{}) {
        Log::Error(LogLevelInstance,
                   "Level instance actor cannot load level {Level}: it has no entity ID in this "
                   "world",
                   request.level.asset.value);
        Fail(actor);
        return;
    }

    if (!fromServer) {
        request.source.instance = DeriveLevelInstanceGuid(entity);
        request.source.level = request.level.asset;
    }

    if (leaving_.Find(request.source.instance) != Array<Guid>::NotFound ||
        IsHeldByLeavingActor(actor, request.source.instance)) {
        // 옛 Level의 Actor와 Entity ID가 같아 정리된 뒤에 읽는다.
        if (const usize index = FindEntry(actor); index != Array<Entry>::NotFound) {
            entries_[index].pendingLoad = true;
        }

        return;
    }

    auto rootTransform = RootWorldTransform(world, request.root);
    if (!rootTransform) {
        Log::Error(LogLevelInstance,
                   "Level instance {Actor} could not read its root transform to load level "
                   "{Level}: {Error}",
                   entity, request.level.asset.value, ErrorCodeName(rootTransform.Error()));
        Fail(actor);
        return;
    }

    if (!fromServer) {
        request.source.transform = rootTransform.Value();
    }

    // 계보(I5): Actor가 든 Level을 읽은 소유 항목이 있으면 그 계보, 없으면 그 Level의 asset 하나에
    // 요청할 asset을 더한다. 앞 사슬에 이미 있으면 고리다.
    Array<AssetId> lineage(*allocator_);
    Result<void> built = Result<void>::Success();
    if (auto level = world.GetActorLevel(actor); level) {
        const usize owner = FindEntryByLevel(level.Value());
        if (owner != Array<Entry>::NotFound) {
            built = lineage.TryAppend(entries_[owner].lineage);
        } else if (auto asset = world.GetLevelAsset(level.Value());
                   asset && !asset.Value().IsNull()) {
            built = lineage.TryPushBack(asset.Value());
        }
    }

    if (built && lineage.Find(request.level.asset) != Array<AssetId>::NotFound) {
        Log::Error(LogLevelInstance,
                   "Level instance {Actor} would load level {Level} inside itself", entity,
                   request.level.asset.value);
        Fail(actor);
        return;
    }

    if (built) {
        built = lineage.TryPushBack(request.level.asset);
    }

    if (!built) {
        Log::Error(LogLevelInstance, "Level instance {Actor} could not load level {Level}: {Error}",
                   entity, request.level.asset.value, ErrorCodeName(built.Error()));
        Fail(actor);
        return;
    }

    LevelLoadOptions options;
    options.levelTransform = request.source.transform;
    options.levelInstanceGuid = request.source.instance;

    auto callback = LevelLoadCallback::TryCreate(
        *allocator_,
        [this, actor](Result<LoadedLevel> loaded) noexcept { OnLoaded(actor, Move(loaded)); });
    if (!callback) {
        Log::Error(LogLevelInstance, "Level instance {Actor} could not load level {Level}: {Error}",
                   entity, request.level.asset.value, ErrorCodeName(callback.Error()));
        Fail(actor);
        return;
    }

    const usize index = FindEntry(actor);
    if (index == Array<Entry>::NotFound) {
        return;
    }

    entries_[index].lineage = Move(lineage);
    entries_[index].source = request.source;
    entries_[index].root = rootTransform.Value();
    entries_[index].rootChecked = request.root.IsNull();
    entries_[index].state = LevelInstanceState::Loading;
    auto ticket = loader_->RequestLevel(request.level, options, Move(callback.Value()));
    if (!ticket) {
        Log::Error(LogLevelInstance, "Level instance {Actor} could not load level {Level}: {Error}",
                   entity, request.level.asset.value, ErrorCodeName(ticket.Error()));
        Fail(actor);
        return;
    }

    // 요청은 callback을 그 자리에서 부르지 않지만, 항목을 다시 찾아 티켓을 맡긴다.
    if (const usize after = FindEntry(actor); after != Array<Entry>::NotFound) {
        entries_[after].ticket = Move(ticket.Value());
    }
}

void LevelInstanceSubsystem::Fail(ObjectHandle actor) noexcept {
    if (const usize index = FindEntry(actor); index != Array<Entry>::NotFound) {
        entries_[index].ticket.Release();
        entries_[index].state = LevelInstanceState::Failed;
    }
}

void LevelInstanceSubsystem::OnLoaded(ObjectHandle actor, Result<LoadedLevel> loaded) noexcept {
    const usize index = FindEntry(actor);
    if (index == Array<Entry>::NotFound) {
        // 항목을 지울 때 티켓을 먼저 놓으므로 오지 않는다. 와도 Level은 World 종료가 정리한다.
        return;
    }

    Entry& entry = entries_[index];
    const AssetId asset =
        entry.lineage.Size() != 0 ? entry.lineage[entry.lineage.Size() - 1] : AssetId{};
    if (!loaded) {
        Log::Error(LogLevelInstance, "Level instance {Actor} could not load level {Level}: {Error}",
                   world_->GetEntityId(actor), asset.value, ErrorCodeName(loaded.Error()));
        entry.ticket.Release();
        entry.state = LevelInstanceState::Failed;
        entry.pendingReload = false;
        return;
    }

    const auto leaving = world_->IsLevelPendingDestroy(loaded.Value().Level());
    if (!leaving || leaving.Value()) {
        // 편입하는 동안 게임이 그 Level을 없앴다. 다 읽은 뒤에 없앤 것과 같다(OnLevelChanged).
        entry.ticket.Release();
        entry.state = LevelInstanceState::None;
        entry.pendingReload = false;
        return;
    }

    // 소유 연결(Level → 항목)을 여기서 적는다 — 안쪽 Actor의 등록 hook은 편입 안에서 줄에만
    // 들어가고 다음 처리 때 이 연결로 계보를 잇는다(I5).
    entry.loaded = Move(loaded.Value());
    entry.state = LevelInstanceState::Loaded;
    entry.ticket.Release();
    WriteSource(actor, entry.source);
}

void LevelInstanceSubsystem::CheckNextRoot() noexcept {
    if (entries_.IsEmpty()) {
        return;
    }

    nextRoot_ = nextRoot_ < entries_.Size() ? nextRoot_ : 0;
    Entry& entry = entries_[nextRoot_];
    ++nextRoot_;
    if (entry.state != LevelInstanceState::Loaded || entry.rootChecked) {
        return;
    }

    ObjectHandle root{};
    auto read =
        world_->With<LevelInstanceActor>(entry.actor, [&](LevelInstanceActor& instance) noexcept {
            root = instance.RootComponent();
        });
    auto now = read ? RootWorldTransform(*world_, root) : Result<Transform>::Failure(read.Error());
    if (!now) {
        // Actor가 없어지는 중이다.
        return;
    }

    const Transform& at = now.Value();
    if (Distance(at.translation, entry.root.translation) <= MovedRootCentimeters &&
        AngularDistance(at.rotation, entry.root.rotation) <= MovedRootRadians) {
        return;
    }

    entry.rootChecked = true;
    Log::Warning(LogLevelInstance,
                 "Level instance {Actor} moved after its level {Level} was loaded. The level stays "
                 "where it was loaded",
                 world_->GetEntityId(entry.actor), entry.source.level.value);
}

} // namespace rocks
