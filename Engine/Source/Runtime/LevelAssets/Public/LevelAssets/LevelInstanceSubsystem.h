#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/TypeKey.h>
#include <LevelAssets/LevelInstanceSource.h>
#include <LevelAssets/LevelLoader.h>
#include <World/World.h>

namespace rocks {

class StringBuilderBase;

// LevelInstanceActor의 레벨 읽기·내리기를 맡는 World Subsystem이다(UE ULevelInstanceSubsystem —
// Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42.3절 I2). 게임·Tryout World 전용이고
// LevelLoader에 의존한다. Actor의 등록 hook은 Register로 읽기를, 정리 hook은 Unregister로 내리기를
// 줄에만 넣는다. 줄은 OnTick(pause 중에도)이 내리기 먼저, 읽기 나중으로 처리한다(UE
// UpdateStreamingState와 같은 순서 — hook 안에서 Level을 만들거나 지우지 않는다).
//
// 읽기: LevelLoader::RequestLevel에 그 순간 Actor root의 월드 Transform(레벨 Transform —
// 16.42.2절)과 Actor의 World 안 Entity ID로 유도한 인스턴스 Guid(I3)를 넘긴다. 읽은 뒤 Actor를
// 옮겨도 Level은 그대로다(I4). 고리(자기 레벨을 다시 읽음 — A→A, A→B→A)는 Error 한 줄을 내고 읽지
// 않는다(I5). 실패는 Error 한 줄과 Failed이고 다시 시도하지 않는다. 같은 인스턴스 Guid의 옛 Level이
// 내려가는 중이면 정리될 때까지 읽기를 미룬다. World::RequestLevelReload를 받으면 내렸다 다시
// 읽는다. 읽은 뒤 Actor의 root가 움직이면 한 번 경고한다.
//
// 서버에서 받은, 게임이 만든 Actor는 자기 값 대신 LevelInstanceActor::Source를 쓴다. 비어 있으면
// 기다린다(Docs/Design/GameNetworking 6.50절).
//
// 호스트가 World Subsystem 목록에 넣는다(LevelAssets 모듈 시작이 World catalog에 올린다):
//   config.worldSubsystems.TryPushBack(LevelLoader::Type());
//   config.worldSubsystems.TryPushBack(LevelInstanceSubsystem::Type());
//
// 사용 예(결과 보기):
//   auto* instances = world.GetSubsystem<LevelInstanceSubsystem>();
//   if (instances->GetState(actor) == LevelInstanceState::Loaded) {
//       const ObjectHandle level = instances->GetLoadedLevel(actor);
//   }
//
// 스레드: World의 게임 스레드 전용이다.
enum class LevelInstanceState : uint8 {
    // 줄에 없거나 아직 처리하지 않았다(레벨이 비었거나, 서버의 값을 기다리거나, 다른 경로로
    // Level이 지워진 뒤 포함).
    None,
    // LevelLoader 요청이 진행 중이다.
    Loading,
    // 편입이 끝났다(GetLoadedLevel이 Level을 돌려준다).
    Loaded,
    // 요청·로드·고리 검사가 실패했다(Error 로그 — 다시 시도하지 않는다).
    Failed,
};

class ROCKS_LEVELASSETS_API LevelInstanceSubsystem final : public WorldSubsystem {
public:
    // 인스턴스 Guid 유도 도메인이다(I3 — DeriveGuid(이 값, [GuidBytes(Actor의 World 안 Entity
    // ID)])).
    static constexpr const char* LevelInstanceDomain = "Rocks.LevelAssets.LevelInstance.v1";

    // World 안 Entity ID가 entity인 LevelInstanceActor가 읽는 Level의 레벨 인스턴스 Guid다(I3).
    // 쿠킹이 안쪽 레벨을 바깥 레벨에 구울 때도 이 값을 쓰므로, 안쪽 Actor의 Entity ID가 별도
    // Level로 읽을 때와 같다(Docs/Design/WorldStreaming 3.8절 3).
    static Guid DeriveLevelInstanceGuid(const Guid& entity) noexcept;

    explicit LevelInstanceSubsystem(Allocator& allocator) noexcept;
    ~LevelInstanceSubsystem() override;
    LevelInstanceSubsystem(const LevelInstanceSubsystem&) = delete;
    LevelInstanceSubsystem& operator=(const LevelInstanceSubsystem&) = delete;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "LevelInstance", 게임·Tryout World 전용 —
    // WorldSubsystemGameOnly, LevelLoader 필수 의존).
    static WorldSubsystemType Type() noexcept;

    // LevelLoader를 찾고 레벨 listener를 건다. 오류: 할당 실패.
    Result<void> Initialize(World& world) noexcept override;
    // 대기 티켓을 모두 놓고(callback이 오지 않는다) listener를 뗀다. 편입한 Level은 내리지 않는다
    // (World 종료가 정리한다 — I10).
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    // 읽기·내리기는 pause 중에도 진행한다(LevelLoader와 같다).
    bool TickWhenPaused() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

    // 줄을 처리한다(OnTick과 같다 — 틱 없는 도구·시험). LevelLoader의 Advance는 따로 부른다.
    void Advance() noexcept;

    // 읽기를 줄에 넣는다(LevelInstanceActor의 등록 hook — 게임 코드가 부르지 않는다). 이미 줄에
    // 있거나 처리 중이면 그대로다. 할당 실패는 Error 로그다.
    void Register(ObjectHandle actor) noexcept;

    // 내리기를 줄에 넣는다(정리 hook — 게임 코드가 부르지 않는다). 줄에 없으면 무동작이다.
    void Unregister(ObjectHandle actor) noexcept;

    // actor가 서버의 Source를 새로 받았다(LevelInstanceActor가 부른다 — 게임 코드가 부르지
    // 않는다). 읽은 것이 있으면 내리고 새 값으로 다시 읽는다.
    void OnSourceReceived(ObjectHandle actor) noexcept;

    // actor의 상태다(줄에 없으면 None).
    LevelInstanceState GetState(ObjectHandle actor) const noexcept;

    // actor가 읽은 Level이다(Loaded가 아니면 null).
    ObjectHandle GetLoadedLevel(ObjectHandle actor) const noexcept;

    // level을 읽은 LevelInstanceActor다(이 Subsystem이 읽은 Level이 아니면 null).
    ObjectHandle GetOwner(ObjectHandle level) const noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept;

        ObjectHandle actor{};
        LevelInstanceState state = LevelInstanceState::None;
        bool pendingLoad = false;
        bool pendingUnload = false;
        // 읽은 Level을 내렸다 다시 읽는다. 편입하는 도중에 부탁받았으면 다 읽은 뒤에 한다.
        bool pendingReload = false;
        // 다시 읽는 까닭이 서버의 새 값이다. 그 전에 Level이 없어져도 새 값으로 읽는다.
        bool sourceChanged = false;
        // root가 움직인 것을 알렸거나 볼 수 없다.
        bool rootChecked = false;
        LevelLoadTicket ticket;
        LoadedLevel loaded;
        // 이 인스턴스까지의 레벨 asset 사슬이다(바깥부터, 마지막이 이 Actor가 읽는 레벨 — I5).
        Array<AssetId> lineage;
        // 읽을 때 쓴 값과 그때의 root 자리다.
        LevelInstanceSource source;
        Transform root;
    };

    static void OnLevelChanged(void* owner, World& world, ObjectHandle level,
                               LevelChange change) noexcept;
    static bool OnReload(void* owner, World& world, ObjectHandle level) noexcept;
    // World::IsLoadSettled의 답이다.
    static bool IsLoadSettled(void* owner, World& world, StringBuilderBase* waiting) noexcept;

    usize FindEntry(ObjectHandle actor) const noexcept;
    usize FindEntryByLevel(ObjectHandle level) const noexcept;
    // 그 인스턴스 Guid로 읽는 중인 항목이다.
    usize FindEntryLoading(const Result<Guid>& instance) const noexcept;
    // 파괴를 기다리는 다른 Actor가 그 인스턴스 Guid를 쥐고 있는지다.
    bool IsHeldByLeavingActor(ObjectHandle actor, const Guid& instance) const noexcept;
    // actor가 서버의 값이 아니라 자기 값과 Entity ID로 읽는지다. 복제하는 레벨에 놓인 것이 그렇다.
    // 어느 컴퓨터에서나 같은 값이 나온다.
    bool UsesOwnValues(ObjectHandle actor) const noexcept;
    void ProcessUnloads() noexcept;
    // 내리고 다시 읽기를 줄에 넣는다.
    void UnloadForReload(usize index) noexcept;
    void ProcessLoads() noexcept;
    // 내려가는 중인 Level의 인스턴스 Guid를 모은다.
    Result<void> CollectLeaving() noexcept;
    // 인스턴스 하나의 root가 읽은 뒤에 움직였는지 본다.
    void CheckNextRoot() noexcept;
    // 게임이 만든 actor에 서버가 읽은 값을 적는다. 클라이언트이거나 UsesOwnValues면 무동작이다.
    void WriteSource(ObjectHandle actor, const LevelInstanceSource& source) noexcept;
    void StartLoad(ObjectHandle actor) noexcept;
    void Fail(ObjectHandle actor) noexcept;
    void OnLoaded(ObjectHandle actor, Result<LoadedLevel> loaded) noexcept;

    Allocator* allocator_ = nullptr;
    World* world_ = nullptr;
    LevelLoader* loader_ = nullptr;
    bool listening_ = false;
    Array<Entry> entries_;
    // 처리 차례의 Actor 사본이다(처리 중 Register·Unregister가 entries_를 바꿔도 안전하게).
    Array<ObjectHandle> snapshot_;
    // 이번 처리에서 내려가는 중인 Level의 인스턴스 Guid다.
    Array<Guid> leaving_;
    // 다음에 root를 볼 항목이다.
    usize nextRoot_ = 0;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::LevelInstanceSubsystem, ROCKS_LEVELASSETS_API)
