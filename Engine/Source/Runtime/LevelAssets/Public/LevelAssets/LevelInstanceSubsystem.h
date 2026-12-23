#pragma once

#include <Core/Containers/Array.h>
#include <Core/TypeKey.h>
#include <LevelAssets/LevelLoader.h>
#include <World/World.h>

namespace rocks {

// LevelInstanceActor의 레벨 읽기·내리기를 맡는 World Subsystem이다(UE ULevelInstanceSubsystem —
// Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42.3절 I2). 게임·Tryout World 전용이고
// LevelLoader에 의존한다. Actor의 등록 hook은 Register로 읽기를, 정리 hook은 Unregister로 내리기를
// 줄에만 넣는다. 줄은 OnTick(pause 중에도)이 내리기 먼저, 읽기 나중으로 처리한다(UE
// UpdateStreamingState와 같은 순서 — hook 안에서 Level을 만들거나 지우지 않는다).
//
// 읽기: LevelLoader::RequestLevel에 그 순간 Actor root의 월드 Transform(레벨 Transform —
// 16.42.2절)과 Actor의 World 안 Entity ID로 유도한 인스턴스 Guid(I3)를 넘긴다. 읽은 뒤 Actor를
// 옮겨도 Level은 그대로다(I4). 고리(자기 레벨을 다시 읽음 — A→A, A→B→A)는 Error 한 줄을 내고 읽지
// 않는다(I5). 실패는 Error 한 줄과 Failed이고 다시 시도하지 않는다.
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
    // 줄에 없거나 아직 처리하지 않았다(레벨이 비었거나 다른 경로로 Level이 지워진 뒤 포함).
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
        LevelLoadTicket ticket;
        LoadedLevel loaded;
        // 이 인스턴스까지의 레벨 asset 사슬이다(바깥부터, 마지막이 이 Actor가 읽는 레벨 — I5).
        Array<AssetId> lineage;
    };

    static void OnLevelChanged(void* owner, World& world, ObjectHandle level,
                               LevelChange change) noexcept;

    usize FindEntry(ObjectHandle actor) const noexcept;
    usize FindEntryByLevel(ObjectHandle level) const noexcept;
    void ProcessUnloads() noexcept;
    void ProcessLoads() noexcept;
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
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::LevelInstanceSubsystem, ROCKS_LEVELASSETS_API)
