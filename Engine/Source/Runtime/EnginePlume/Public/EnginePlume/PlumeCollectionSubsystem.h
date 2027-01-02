#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetVersionWatch.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/TypeKey.h>
#include <EnginePlume/PlumeCollectionValues.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeCollectionLayout.h>
#include <Plume/PlumeCollectionStore.h>
#include <World/World.h>
#include <WorldIntegration/Materials/ParameterCollectionChange.h>

namespace rocks {

class NamePool;
class ObjectRegistry;
class ParameterCollectionSubsystem;
struct ObjectAccessContext;
class PlumeParameterCollection;
struct PlumeSystemRuntimeData;

// World 하나의 매개변수 컬렉션 값이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.4절 — UE UNiagaraWorldManager의 컬렉션 인스턴스 표).
// 이름 "PlumeCollections", Game·Editor·Tryout·Preview·전용 서버 World 모두에 생긴다(PUD542).
// PlumeWorldSubsystem은 이 subsystem을 선택 의존으로 둔다(PUD555).
//
// 값의 키는 자산 AssetId다. 자산은 World의 자산 관리자(ComponentAssetLoader::Manager)에 상주해
// 있어야 한다. 처음 부를 때 레이아웃을 만들고 기본 인스턴스(또는 그 인스턴스 자산)의 override를
// 입히고 DataPort 매개변수의 포트 실행 객체를 만든다. 자산 객체는 바꾸지 않는다(PUD534).
//
// 사용 예:
//   PlumeCollectionSubsystem* collections = world.GetSubsystem<PlumeCollectionSubsystem>();
//   auto values = collections->WorldValues(windId);
//   if (values) {
//       (void)world.With<PlumeCollectionValues>(
//           values.Value().Handle(), [](PlumeCollectionValues& wind) noexcept {
//               return wind.Store()->SetFloat("Strength", 3.0f);   // 다음 프레임부터 읽힌다
//           });
//   }
//
// 값 객체는 World Registry 객체라 handle로 주고받는다(PUD556).
//
// 스레드: World 게임 스레드 전용이다.
class ROCKS_ENGINEPLUME_API PlumeCollectionSubsystem final : public WorldSubsystem {
public:
    explicit PlumeCollectionSubsystem(Allocator& allocator) noexcept;
    ~PlumeCollectionSubsystem() override;

    PlumeCollectionSubsystem(const PlumeCollectionSubsystem&) = delete;
    PlumeCollectionSubsystem& operator=(const PlumeCollectionSubsystem&) = delete;

    // World subsystem 목록에 넣을 생성 정보다(이름 "PlumeCollections", 모든 World — 미리보기 포함).
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    // 쥔 값(World 값·사본)과 레이아웃 캐시를 놓는다. 뒤로 값을 만들 수 없다.
    void Deinitialize(World& world) noexcept override;

    // 컬렉션 하나의 World 값이다(처음 부를 때 만든다). 기본 인스턴스가 없으면 컬렉션 기본값만
    // 쓰고, 기본 인스턴스의 collection이 이 컬렉션이 아니면 Warning 뒤 입히지 않는다.
    // 오류: 자산 관리자 없음 NotReady, 자산이 상주하지 않음 NotFound(관리자 오류), 컬렉션이 아님
    // TypeMismatch, 잘못된 컬렉션 CorruptData, 포트 실행 객체 만들기 오류(Error 로그), 정리 뒤
    // WrongContext, 할당 실패.
    Result<WeakObjectRef<PlumeCollectionValues>> WorldValues(AssetId collection) noexcept;

    // 인스턴스 자산 하나의 World 사본이다(시스템 override — PUD535). 만드는 법은 World 값과 같고 그
    // 자산의 override를 입힌다. 오류: WorldValues와 같고, 인스턴스의 collection이 null이면
    // InvalidArgument와 Error다.
    Result<WeakObjectRef<PlumeCollectionValues>> InstanceValues(AssetId instance) noexcept;

    // 새 값이다(컴포넌트 override용 — C++). seed가 비면 World 값을 처음 만들 때와 같은 값이고,
    // 있으면 그 인스턴스 자산의 override를 입힌다(seed의 컬렉션이 다르면 InvalidArgument). 돌려준
    // RootRef가 수명을 정한다(subsystem은 약하게 센다). 오류: WorldValues와 같다.
    Result<RootRef<PlumeCollectionValues>> CreateValues(AssetId collection,
                                                        AssetId seed = AssetId{}) noexcept;

    // 머티리얼 파라미터 컬렉션 연결(sourceMaterialCollection — Docs/Design/Plume/
    // 12-GameplayIntegration/12.13-Pu11a3MaterialCollectionLink.ko.md): World 값은 그 World의
    // 머티리얼 컬렉션 값(ParameterCollectionSubsystem)을 따라간다. 머티리얼 Set·ResetValues 알림이
    // 이어진 항목의 written에 바로 쓰고, 효과는 다음 반영부터 본다. 만든 값은 만들 때 한 번 받고,
    // 사본(시스템 override)은 자산 값 그대로다(PUD561). 이어진 이름의 Plume Set은 Unsupported다.
    //
    // 살아 있는 모든 값의 저장소를 반영한다(PUD536 — PlumeWorldSubsystem이 프레임 처음에 부른다).
    // 먼저 자산 새 판을 본다(12.12.8절 — PUD546): 쥔 컬렉션·인스턴스 자산이 지난 판이 되면 새 판을
    // 요청하고, 받은 다음 프레임에 그 자산에서 만든 값을 새 기본값으로 다시 채운다(게임이 Set한
    // 값은 버린다). 모양과 객체가 같으면 같은 저장소를 제자리에서 고치고, 다르면 값 객체가 새
    // 저장소를 둔다(묶인 인스턴스는 옛 저장소를 읽다가 다시 컴파일된 시스템으로 다시 활성할 때
    // 옮긴다).
    void PublishAll() noexcept;

    // 값 객체의 지금 저장소다. 지워졌거나 값 객체가 아니면 null이다.
    SharedPtr<PlumeCollectionStore> StoreOf(ObjectHandle values) noexcept;

    // data의 형식 컬렉션 표 차례로 저장소를 고른다(12.12.5절 해석 순서): overrides(컴포넌트
    // override 값 객체 — 같은 컬렉션, 지워진 것은 건너뜀), 실행 데이터의 시스템 override 인스턴스
    // (InstanceValues), World 값. 표가 비면 out도 빈 채 성공이다. 오류: 그 값 만들기 오류(out은
    // 비어 있다).
    Result<void> ResolveStores(const PlumeSystemRuntimeData& data,
                               Span<const ObjectHandle> overrides,
                               Array<SharedPtr<PlumeCollectionStore>>& out) noexcept;

private:
    // 머티리얼 컬렉션 하나를 따라가는 상태다(12.13.6절 — 관찰자는 컬렉션마다 하나).
    struct MaterialFollow {
        explicit MaterialFollow(Allocator& allocator) noexcept : warnedMissing(allocator) {
        }

        AssetId material{};
        ParameterCollectionObserverHandle observer;
        bool observed = false;
        // Reloaded 뒤 다음 반영에서 연결 표를 다시 만든다.
        bool relink = false;
        // 머티리얼 월드 값이 없다고 알린 Plume 컬렉션이다(레이아웃마다 한 번 — 12.13.6절).
        Array<AssetId> warnedMissing;
        // 관찰자 걸기 오류·Use 오류·Failed를 한 번씩만 알린다.
        bool warnedObserve = false;
        bool warnedUse = false;
        bool warnedFailed = false;
    };

    // 값 하나를 만든다(collection 자산의 레이아웃, seed 인스턴스 자산 또는 — seed가 비면 — 기본
    // 인스턴스 입힘, 포트 실행 객체).
    // material: 0 받지 않음(사본), 1 만들 때 한 번(만든 값), 2 따라감(World 값 — PUD561).
    Result<RootRef<PlumeCollectionValues>> MakeValues(AssetId collection, AssetId seed,
                                                      uint8 material) noexcept;
    // 값 하나의 저장소를 만든다(MakeValues의 본문). reuse가 있고 새 레이아웃과 모양·객체가 같으면
    // reuse를 새 기본값으로 되돌려 그것을 준다(자산 새 판의 제자리 갱신).
    Result<SharedPtr<PlumeCollectionStore>>
    BuildStore(AssetId collection, AssetId seed,
               const SharedPtr<PlumeCollectionStore>& reuse) noexcept;
    Result<SharedPtr<PlumeCollectionStore>>
    BuildStoreBody(AssetId collection, AssetId seed,
                   const SharedPtr<PlumeCollectionStore>& reuse) noexcept;
    // 지난 판이 된 쥔 자산의 새 판을 요청한다.
    void RequestChangedAssets(AssetManager& manager) noexcept;
    // 받은 새 판으로 lease를 바꾸고 그 자산에서 만든 값을 다시 채운다.
    void ApplyAssetChanges() noexcept;
    // 값 하나를 다시 채운다(실패는 Error 로그 — 옛 값이 그대로다). 새 저장소로 바꿨으면 옛 저장소를
    // 준다(아니면 null).
    SharedPtr<PlumeCollectionStore> RefreshValues(ObjectHandle values) noexcept;
    // 옛 저장소를 아무도 읽지 않게 된 옛 판 lease를 놓는다.
    void ReleaseRetired() noexcept;
    // 새 판 요청의 준비 통지다(inbox가 열려 있을 때).
    void OnAssetReady(AssetId asset, uint64 serial, Result<AssetLease> lease) noexcept;
    // 인스턴스 자산의 컬렉션 자산 id다. 오류: 찾기 오류, collection이 null이면
    // InvalidArgument(Error).
    Result<AssetId> InstanceCollection(AssetId instance) noexcept;
    // collection 자산의 레이아웃이다(AssetId와 자산 객체마다 하나 — 캐시).
    // sourceMaterialCollection이 있으면 상주한 머티리얼 컬렉션을 펼쳐 연결 표를 얹는다(12.13.4절 —
    // 펼치기 실패는 Error 로그와 그 오류).
    Result<SharedPtr<const PlumeCollectionLayout>>
    LayoutOf(AssetId collection, ObjectHandle object, const PlumeParameterCollection& asset,
             ObjectRegistry& registry, const ObjectAccessContext& access, NamePool& names) noexcept;
    // layout에 머티리얼 연결 표를 얹는다(연결이 없으면 그대로).
    Result<SharedPtr<const PlumeCollectionLayout>>
    LinkMaterial(SharedPtr<const PlumeCollectionLayout> layout,
                 const PlumeParameterCollection& asset, ObjectRegistry& registry,
                 const ObjectAccessContext& access, NamePool& names) noexcept;
    // 그 World의 머티리얼 컬렉션 값이다(없으면 null).
    ParameterCollectionSubsystem* Materials() const noexcept;
    // store의 머티리얼을 쓰기 시작한다. follow면 관찰자를 건다. 머티리얼이 Ready면 이어진 값을 모두
    // 쓰고 곧바로 반영한다(처음 값 — 나눠 쓰기 전).
    void StartMaterial(PlumeCollectionStore& store, bool follow) noexcept;
    MaterialFollow* FindFollow(AssetId material) noexcept;
    // store의 이어진 항목에 지금 머티리얼 값을 쓴다. change가 있으면 그 이름만이다.
    void FillFromMaterial(PlumeCollectionStore& store,
                          const ParameterCollectionChange* change) noexcept;
    // 머티리얼을 따르는 World 값마다 FillFromMaterial을 부른다.
    void FillFollowers(AssetId material, const ParameterCollectionChange* change) noexcept;
    void OnMaterialChanged(const ParameterCollectionChange& change) noexcept;
    // Reloaded된 머티리얼의 연결 표를 다시 만들어 저장소 레이아웃을 바꾼다(반영 때).
    void RelinkMaterials() noexcept;
    // handle이 World 값인가, 만든 값인가.
    bool IsWorldValue(ObjectHandle handle) const noexcept;
    bool IsCreatedValue(ObjectHandle handle) const noexcept;
    AssetManager* Manager() const noexcept;
    // asset의 상주 lease를 쥐고(처음 부를 때 얻는다) 대표 객체 handle을 준다. 오류: 상주하지 않음
    // (AcquireResidentLease — Error 로그), 할당 실패.
    Result<ObjectHandle> HoldAsset(AssetManager& manager, AssetId asset, const char* what) noexcept;

    struct Held {
        AssetId asset{};
        RootRef<PlumeCollectionValues> values;
    };
    struct HeldAsset {
        AssetId asset{};
        AssetLease lease;
        AssetVersionWatch watch;
        // 새 판 요청(serial 0이면 없음)과 받은 새 판(다음 PublishAll이 바꾼다).
        LoadTicket nextTicket;
        uint64 nextSerial = 0;
        AssetLease nextLease;
        bool failed = false;
    };

public:
    // 준비 callback이 잡는 공유 통지 창이다(구현 세부 — subsystem이 사라진 뒤 온 callback이 본다).
    struct Inbox {
        PlumeCollectionSubsystem* owner = nullptr;
    };

private:
    // 모양이 바뀐 새 판 뒤에도 옛 저장소를 읽는 인스턴스를 위해 쥐는 옛 판이다.
    struct Retired {
        explicit Retired(Allocator& allocator) noexcept : leases(allocator), stores(allocator) {
        }

        Array<AssetLease> leases;
        Array<SharedPtr<PlumeCollectionStore>> stores;
    };
    struct CachedLayout {
        AssetId asset{};
        ObjectHandle object{};
        SharedPtr<const PlumeCollectionLayout> layout;
    };

    Allocator& allocator_;
    World* world_ = nullptr;
    Array<Held> worldValues_;
    Array<Held> instanceValues_;
    Array<WeakObjectRef<PlumeCollectionValues>> created_;
    Array<CachedLayout> layouts_;
    Array<HeldAsset> assets_;
    Array<Retired> retired_;
    Array<UniquePtr<MaterialFollow>> materials_;
    SharedPtr<Inbox> inbox_;
    uint64 seenRefreshes_ = 0;
    uint64 nextSerial_ = 1;
    bool assetsReady_ = false;
    bool recheck_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PlumeCollectionSubsystem, ROCKS_ENGINEPLUME_API)
