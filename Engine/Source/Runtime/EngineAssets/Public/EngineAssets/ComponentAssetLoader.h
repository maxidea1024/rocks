#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetVersionWatch.h>
#include <Base/TypeTraits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/TypeKey.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

// World 컴포넌트의 에셋 참조를 lease로 바꾸는 공용 로드 시스템이다(Docs/Design/EngineRuntime 33장 —
// CR4 로드 시스템, UE의 레벨과 함께 로드되는 하드 참조·FStreamableManager::RequestAsyncLoad 자리).
// 컴포넌트가 (자기 handle, slot)으로 요청하면 AssetManager 준비 callback(Game lane — 엔진에서는
// 프레임 시작 Pump, World Tick 전)에서 컴포넌트 타입의 통지 함수를 부른다. 통지 함수는 lease로
// 로드 사본을 만들어 컴포넌트에 넣는다(33.4절). 항목은 lease를 쥐어 에셋을 상주시키고, 같은 slot의
// 새 요청·Release·컴포넌트 해제·World 종료가 놓는다.
//
// 에디터에서 에셋이 다시 저장되면(AssetManager::RefreshAssets) 새 판을 로드해 같은 통지 함수를 다시
// 부른다(ComponentAssetReady::refreshed — Docs/Design/RocksStrata 49.5절). 그때까지 항목은 옛
// lease를 쥔다. 화면을 만드는 쪽(RenderSceneConnection)이 프레임마다 RequestChangedAssets를 부른다.
//
// 호스트가 World Subsystem 목록에 넣는다:
//   config.worldSubsystems.TryPushBack(ComponentAssetLoader::Type());
// 엔진 목록에 EngineAssetsSubsystemType()이 있으면 그 AssetManager에 묶인다. 없으면 바깥 계약 키
// AssetManager(에디터 셸)나 BindManager(도구·시험)로 묶는다.
//
// 사용 예(컴포넌트 등록):
//   if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
//       auto requested = loader->Request(Handle(), MySlot, asset, GeneratedType<Thing>::Id(),
//                                        &MyComponent::OnThingReady);
//       pending_ = requested.IsOk();
//   }
//
// 스레드: AssetManager 소유 스레드(Game)이자 World의 게임 스레드 전용이다. 함수는 통지 함수
// 안에서도 부를 수 있다(33.3절 2).
namespace rocks {

class ComponentAssetLoader;

// 같은 대표 에셋 객체를 읽은 통지들이 나누는 파생 값의 기반이다(33.5절 공유 값 — UE 컴포넌트들이
// 메시의 BodySetup 하나를 쓰는 자리). 여러 컴포넌트가 읽으므로, 넣은 뒤에는 이미 나눠 준 내용을
// 바꾸지 않는다. 쓰는 쪽이 나중에 만든 파생 값을 게임 스레드에서 목록에 더하는 것은 된다(스마트
// 오브젝트의 실행 사본 목록).
//
// 사용 예(통지 함수 안):
//   struct SharedThing final : ComponentAssetShared { ... };
//   SharedPtr<const SharedThing> found = ready.loader->FindShared<SharedThing>(ready);
//   if (!found) { /* 읽어 만들고 */ (void)ready.loader->AddShared(ready, made); }
struct ComponentAssetShared {
    virtual ~ComponentAssetShared() = default;
};

// 준비 통지 값이다. 통지 함수 호출 동안만 유효하다.
struct ComponentAssetReady {
    World* world = nullptr;
    // 통지를 보낸 loader다(공유 값 FindShared·AddShared — 늘 있다).
    ComponentAssetLoader* loader = nullptr;
    // 요청한 컴포넌트다(World::With로 연다 — 이미 사라졌으면 With가 실패한다).
    ObjectHandle component;
    uint32 slot = 0;
    // 요청한 에셋이다(대표 에셋 — 하위 객체 경로는 받지 않는다, 33.6절).
    AssetId asset;
    // 성공이면 묶인 manager와 lease(With로 대표 에셋·패키지를 읽는다), 실패면 nullptr이다.
    AssetManager* manager = nullptr;
    const AssetLease* lease = nullptr;
    // 성공이면 lease의 대표 에셋 객체다(공유 값 키 — 다시 로드하면 바뀐다), 실패면 null이다.
    ObjectHandle object;
    // 실패 코드다(성공이면 None).
    ErrorCode error = ErrorCode::None;
    // 앞서 통지한 요청의 새 판이다(언제나 성공이다 — 새 판의 실패는 통지하지 않는다). 사본을 새
    // 값으로 바꾼다. 앞의 통지가 실패였을 수도 있다.
    bool refreshed = false;
    // 통지 안 사본·공유 값을 만들 할당기다(loader의 할당기 = World 할당기 — 늘 있고 World보다
    // 오래 산다). 컴포넌트는 사본의 배열을 자기 할당기로 복사해 넣고, 바꾸지 않는 SharedPtr 원천은
    // 그대로 나눠 가져도 된다(33.5절).
    Allocator* allocator = nullptr;
};

// 컴포넌트 타입이 주는 통지 함수다(33.4절 — 에셋 범위에서 사본을 만들고, 범위를 나와 World
// 범위에서 넣는다).
using ComponentAssetReadyFn = void (*)(const ComponentAssetReady& ready) noexcept;

// 관측 값이다(시험·진단).
struct ComponentAssetLoaderStats {
    // 받은 요청 누적 수다.
    uint64 requests = 0;
    // 통지를 기다리는 항목 수다.
    uint32 pending = 0;
    // lease를 쥔 항목 수다.
    uint32 held = 0;
    // 새 판을 기다리는 항목 수다(이미 통지한 항목 — pending에 들지 않는다).
    uint32 refreshing = 0;
    // 실패 통지 누적 수다.
    uint64 failed = 0;
    // 버린 늦은 통지 누적 수다(교체·해제 뒤 온 옛 callback, 33.3절 3).
    uint64 staleNotices = 0;
    // 지금 쥔 공유 값 수다(33.5절).
    uint32 sharedValues = 0;
    // 살아 있는 객체 공유 값 수다(33.5절 ERD82 — 약하게 쥔 값 가운데 아직 가진 쪽이 있는 것).
    uint32 objectSharedValues = 0;
};

class ROCKS_ENGINEASSETS_API ComponentAssetLoader final : public WorldSubsystem {
public:
    explicit ComponentAssetLoader(Allocator& allocator) noexcept;
    ~ComponentAssetLoader() override;

    ComponentAssetLoader(const ComponentAssetLoader&) = delete;
    ComponentAssetLoader& operator=(const ComponentAssetLoader&) = delete;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "ComponentAssetLoader", 모든 World 종류).
    static WorldSubsystemType Type() noexcept;

    // 엔진 Subsystem EngineAssetsSubsystem이 있으면 그 AssetManager에 묶는다. 없으면 World 바깥
    // 조회 창의 계약 키 SubsystemKeyOf<AssetManager>()(값은 AssetManager* — 에디터 셸이 viewport
    // AssetManager를 넣는다)에 묶는다. 둘 다 없어도 성공이다(묶이지 않음).
    Result<void> Initialize(World& world) noexcept override;
    // 남은 항목을 모두 놓고 통지 창을 닫는다(뒤에 온 callback은 lease를 놓기만 한다 — 33.3절 5).
    void Deinitialize(World& world) noexcept override;

    // EngineAssets 없는 호스트가 manager를 묶는다. manager는 이 World보다 오래 산다. 오류: 이미
    // 다른 manager에 묶였으면 AlreadyExists(같은 manager는 성공).
    Result<void> BindManager(AssetManager& manager) noexcept;

    // (component, slot)의 에셋을 요청한다. 같은 키가 있으면 먼저 놓는다(교체 — 옛 통지는 오지
    // 않는다). 준비되면 다음 Pump에서 ready를 한 번 부르고(성공·실패), 그 뒤 에셋이 새 판으로 바뀔
    // 때마다 한 번 더 부른다(refreshed — 에디터의 AssetManager만). expectedType이 null이
    // 아니면 대표 에셋이 그 타입이어야 한다(아니면 TypeMismatch 실패 통지).
    //
    // 오류(항목을 만들지 않는다 — 옛 항목은 이미 놓였다): null component·asset·ready는
    // InvalidArgument, 묶인 manager가 없으면 Unsupported, World 종료 뒤 ShuttingDown,
    // AssetManager RequestAsset·OnReady의 오류(매니페스트에 없는 id NotFound 등), 할당 실패.
    Result<void> Request(ObjectHandle component, uint32 slot, AssetId asset, TypeId expectedType,
                         ComponentAssetReadyFn ready) noexcept;

    // 판이 바뀐 항목의 새 판을 요청한다(통지는 뒤의 Pump). 새 판의 로드가 실패하면 Error를 남기고
    // 옛 lease와 사본을 둔다 — 다음 저장 뒤 다시 시도한다. 바뀐 것이 없으면 항목을 훑지 않는다.
    // 프레임마다 부른다. 통지 함수 안에서 부르지 않는다.
    void RequestChangedAssets() noexcept;

    // 새 판 통지(ready.refreshed) 안에서 새 판의 사본을 만들지 못했을 때 부른다. 통지가 끝나면
    // Error를 남기고 항목이 옛 lease로 돌아간다 — 컴포넌트가 둔 옛 사본과 FindLease가 같은 판이고,
    // 다음 저장 뒤 다시 시도한다. 첫 통지에서는 무동작이다.
    void KeepCurrentVersion(const ComponentAssetReady& ready, ErrorCode error) noexcept;

    // 이미 상주한 asset의 항목을 기다리지 않고 만든다(Docs/Design/EngineRuntime 33.3절 7). 로드를
    // 시작하지 않는다. 상주했으면 참이고, out은 준비 통지와 같은 값이다(FindShared·AddShared에
    // 쓴다). 상주하지 않았으면 거짓이고 항목이 없다. 그때 Request를 부른다. 매니페스트에 없는
    // id도 거짓이다. 편집기에서는 처음 쓰는 에셋이 아직 매니페스트에 없기 때문이고, 정말 없는
    // 에셋은 Request가 NotFound로 알린다. ready는 지금 부르지 않는다. 항목의 통지 함수로
    // 기억하기만 한다. 같은 키의 옛 항목은 먼저 놓는다.
    //
    // 사용 예(재생 요청을 받은 자리에서 바로 시작):
    //   ComponentAssetReady ready;
    //   auto resident = loader->AcquireResident(Handle(), slot, asset, &OnReady, ready);
    //   if (resident && resident.Value()) { shared = Read(ready); }
    //
    // out은 이 loader의 다음 Request·AcquireResident·Release·ReleaseAll까지 유효하다.
    // 오류(항목을 만들지 않는다): NotFound를 빼면 Request와 같다. 대표 에셋의 타입은 읽는 쪽이
    // 확인한다.
    Result<bool> AcquireResident(ObjectHandle component, uint32 slot, AssetId asset,
                                 ComponentAssetReadyFn ready, ComponentAssetReady& out) noexcept;

    // 항목(티켓·lease)을 놓는다. 없으면 무동작이다. 통지는 다시 오지 않는다.
    void Release(ObjectHandle component, uint32 slot) noexcept;

    // 그 컴포넌트의 모든 slot을 놓는다.
    void ReleaseAll(ObjectHandle component) noexcept;

    // 준비된 항목의 lease다(없거나 대기·실패면 nullptr). 다음 Request·Release·ReleaseAll까지
    // 유효하다. 나중 읽기(스트리밍 bulk — 33.5절)가 쓴다. 통지 함수 안에서는 lease가 항목 밖에
    // 있어 자기 slot도 nullptr이다 — 통지 안에서는 ready.lease를 쓴다.
    const AssetLease* FindLease(ObjectHandle component, uint32 slot) const noexcept;

    // 첫 통지를 기다리는 slot이 있는지다(새 판을 기다리는 것은 세지 않는다 — 쓸 사본이 이미 있다).
    bool IsPending(ObjectHandle component, uint32 slot) const noexcept;

    // 묶인 manager다(없으면 nullptr).
    AssetManager* Manager() const noexcept {
        return manager_;
    }

    // 통지나 새 판을 기다리는 항목이 있는가다(Stats보다 싸다 — 프레임마다 불러도 된다).
    bool HasPendingAssets() const noexcept {
        return stats_.pending != 0 || stats_.refreshing != 0;
    }

    ComponentAssetLoaderStats Stats() const noexcept;

    // ready의 대표 에셋 객체에 붙은 T 공유 값이다(없거나 실패 통지면 빈 포인터 — 33.5절). 통지
    // 함수 안에서 부른다. T는 ComponentAssetShared에서 파생하고 한 모듈 안에서 넣고 찾는다(키는
    // TypeKeyOf<T>).
    template <class T>
    SharedPtr<const T> FindShared(const ComponentAssetReady& ready) const noexcept {
        static_assert(IsBaseOfV<ComponentAssetShared, T>,
                      "shared values derive from ComponentAssetShared");
        const SharedPtr<ComponentAssetShared>* found =
            FindSharedValue(ready.object, TypeKeyOf<T>());
        if (found == nullptr) {
            return SharedPtr<const T>();
        }

        return SharedPtr<const T>(*found, static_cast<const T*>(found->Get()));
    }

    // ready의 대표 에셋 객체에 T 공유 값을 넣는다. 값은 그 객체를 쥔 항목이 하나라도 있는 동안
    // 산다(마지막 항목이 놓이면 놓는다). 오류: 실패 통지(객체 없음)·빈 값은 InvalidArgument, 같은
    // 키가 있으면 AlreadyExists, 그 객체를 쥔 항목이 없으면(통지 함수가 자기 slot을 놓았고 같은
    // 객체를 쥔 다른 항목도 없음, 또는 holder 등록이 할당 실패 — loader가 Warning) NotFound, 할당
    // 실패.
    template <class T>
    Result<void> AddShared(const ComponentAssetReady& ready, SharedPtr<T> value) noexcept {
        static_assert(IsBaseOfV<ComponentAssetShared, T>,
                      "shared values derive from ComponentAssetShared");
        return AddSharedValue(ready.object, TypeKeyOf<T>(),
                              SharedPtr<ComponentAssetShared>(Move(value)));
    }

    // object(대표 에셋이 hard 참조로 상주시키는 객체 등 — 대표 객체가 아니어도 된다)에 붙은 T 객체
    // 공유 값이다(33.5절 ERD82). loader는 값을 약하게 쥐므로, 값을 가진 쪽이 모두 사라졌거나 없으면
    // 빈 포인터다. T는 ComponentAssetShared에서 파생한다(키는 (object, TypeKeyOf<T>)).
    //
    // 사용 예(통지 함수 안 — 메시가 참조하는 physics asset 사본):
    //   SharedPtr<const PhysicsAssetShared> found =
    //       ready.loader->FindObjectShared<PhysicsAssetShared>(physicsObject);
    //   if (!found) { /* 읽어 만들고 */ (void)ready.loader->AddObjectShared(physicsObject, made); }
    template <class T>
    SharedPtr<const T> FindObjectShared(ObjectHandle object) const noexcept {
        static_assert(IsBaseOfV<ComponentAssetShared, T>,
                      "shared values derive from ComponentAssetShared");
        SharedPtr<ComponentAssetShared> found = FindObjectSharedValue(object, TypeKeyOf<T>());
        if (!found) {
            return SharedPtr<const T>();
        }

        return SharedPtr<const T>(found, static_cast<const T*>(found.Get()));
    }

    // object에 T 객체 공유 값을 약하게 넣는다(값은 호출자와 값을 나눠 가진 쪽이 있는 동안 산다 —
    // loader는 쥐지 않는다). 만료된 항목은 여기서 치운다. 오류: null object·빈 값은
    // InvalidArgument, 같은 키에 살아 있는 값이 있으면 AlreadyExists, 할당 실패.
    template <class T>
    Result<void> AddObjectShared(ObjectHandle object, const SharedPtr<T>& value) noexcept {
        static_assert(IsBaseOfV<ComponentAssetShared, T>,
                      "shared values derive from ComponentAssetShared");
        return AddObjectSharedValue(object, TypeKeyOf<T>(), SharedPtr<ComponentAssetShared>(value),
                                    false);
    }

    // AddObjectShared와 같되 같은 키에 살아 있는 값이 있으면 바꾼다. 객체의 내용이 바뀌어 앞의 값이
    // 맞지 않을 때 쓴다. 앞의 값을 가진 쪽은 그것을 계속 쥔다.
    template <class T>
    Result<void> ReplaceObjectShared(ObjectHandle object, const SharedPtr<T>& value) noexcept {
        static_assert(IsBaseOfV<ComponentAssetShared, T>,
                      "shared values derive from ComponentAssetShared");
        return AddObjectSharedValue(object, TypeKeyOf<T>(), SharedPtr<ComponentAssetShared>(value),
                                    true);
    }

    // 준비 callback이 잡는 공유 통지 창이다(구현 세부 — loader가 사라진 뒤 온 callback이 확인한다).
    struct Inbox {
        ComponentAssetLoader* owner = nullptr;
    };

private:
    struct Key {
        ObjectHandle component;
        uint32 slot = 0;

        bool operator==(const Key&) const noexcept = default;
    };

    struct KeyHash {
        uint64 operator()(const Key& key) const noexcept {
            return HashCombine(Hash<ObjectHandle>{}(key.component), MixHash(key.slot));
        }
    };

    enum class EntryState : uint8 {
        Pending,
        Held,
        Failed
    };

    struct Entry {
        uint64 serial = 0;
        EntryState state = EntryState::Pending;
        AssetId asset;
        // Held 항목이 쥔 대표 에셋 객체다(공유 값 holder — null이면 holder가 아니다).
        ObjectHandle object;
        ComponentAssetReadyFn ready = nullptr;
        TypeId expectedType{};
        LoadTicket ticket;
        AssetLease lease;
        // 마지막으로 요청한 판과, 기다리는 새 판의 순번(0이면 없음)·티켓이다.
        AssetVersionWatch watch;
        uint64 nextSerial = 0;
        LoadTicket nextTicket;
        bool nextFailed = false;
    };

    // 에셋을 요청하고 준비 callback을 건다.
    Result<LoadTicket> RequestTicket(Key key, uint64 serial, AssetId asset,
                                     TypeId expectedType) noexcept;
    void RequestNext(const Key& key, Entry& entry) noexcept;
    // reported: 실패의 원인을 이미 Error로 남겼다(AssetDiagnostic::reported).
    void FailNext(Entry& entry, ErrorCode error, const char* reason, bool reported) noexcept;
    void ReportFailedVersion(const Entry& entry, ErrorCode error, const char* reason,
                             bool reported) const noexcept;

    // 준비 callback이다(inbox가 열려 있을 때 owner가 부른다).
    void OnReady(Key key, uint64 serial, Result<AssetLease> lease, bool reported) noexcept;
    // 항목 하나를 놓는다(관측 값 갱신, Held면 공유 값 holder 해제).
    void Drop(const Entry& entry) noexcept;

    // 공유 값 하나다.
    struct SharedValue {
        const void* type = nullptr;
        SharedPtr<ComponentAssetShared> value;
    };

    // 대표 에셋 객체 하나의 공유 값들이다(타입 수는 작다 — 컴포넌트 종류마다 하나).
    struct SharedObject {
        explicit SharedObject(Allocator& allocator) noexcept : values(allocator) {
        }

        // 그 객체를 쥔 Held 항목 수다.
        uint32 holders = 0;
        Array<SharedValue> values;
    };

    const SharedPtr<ComponentAssetShared>* FindSharedValue(ObjectHandle object,
                                                           const void* type) const noexcept;
    Result<void> AddSharedValue(ObjectHandle object, const void* type,
                                SharedPtr<ComponentAssetShared> value) noexcept;
    // Held가 된 항목을 그 객체의 holder로 센다. 실패(할당)면 holder가 아니다(object를 비운다).
    void AddHolder(Entry& entry) noexcept;
    // holder 하나를 놓고, 마지막이면 그 객체의 공유 값을 놓는다.
    void ReleaseHolder(ObjectHandle object) noexcept;

    // 객체 공유 값 키다(객체 handle + 값 타입 키 — ERD82).
    struct ObjectSharedKey {
        ObjectHandle object;
        const void* type = nullptr;

        bool operator==(const ObjectSharedKey&) const noexcept = default;
    };

    struct ObjectSharedKeyHash {
        uint64 operator()(const ObjectSharedKey& key) const noexcept {
            return HashCombine(Hash<ObjectHandle>{}(key.object),
                               MixHash(static_cast<uint64>(reinterpret_cast<uptr>(key.type))));
        }
    };

    SharedPtr<ComponentAssetShared> FindObjectSharedValue(ObjectHandle object,
                                                          const void* type) const noexcept;
    Result<void> AddObjectSharedValue(ObjectHandle object, const void* type,
                                      const SharedPtr<ComponentAssetShared>& value,
                                      bool replaces) noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    AssetManager* manager_ = nullptr;
    SharedPtr<Inbox> inbox_;
    HashMap<Key, Entry, KeyHash> entries_;
    HashMap<ObjectHandle, SharedObject> shared_;
    // 객체 공유 값(약한 참조 — ERD82)이다.
    HashMap<ObjectSharedKey, WeakPtr<ComponentAssetShared>, ObjectSharedKeyHash> objectShared_;
    uint64 nextSerial_ = 1;
    // 항목을 마지막으로 훑은 때의 AssetManager::CompletedRefreshes와, 그 뒤 다시 훑어야 하는지다.
    uint64 seenRefreshes_ = 0;
    bool recheck_ = false;
    // 지금 통지하는 새 판을 컴포넌트가 읽지 못한 까닭이다(KeepCurrentVersion).
    ErrorCode unreadError_ = ErrorCode::None;
    ComponentAssetLoaderStats stats_;
    bool closed_ = false;
};

} // namespace rocks

// 다른 모듈(WorldIntegration 컴포넌트·시험)이 GetSubsystem<ComponentAssetLoader>()로 찾으므로 모듈
// 사이에 같은 키를 export한다(World/Subsystem.h SubsystemKeyOf).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ComponentAssetLoader, ROCKS_ENGINEASSETS_API)
