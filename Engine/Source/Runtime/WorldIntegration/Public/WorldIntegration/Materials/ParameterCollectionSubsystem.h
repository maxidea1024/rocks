#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Base/Types.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <World/World.h>
#include <WorldIntegration/Materials/ParameterCollectionChange.h>
#include <WorldIntegration/Materials/ParameterCollectionConstants.h>
#include <WorldIntegration/Materials/ParameterCollectionState.h>

namespace rocks {

class ParameterCollectionValues;

// World 하나가 가진 파라미터 컬렉션 값이다(Docs/Design/MaterialSystem 9.8절 — UE
// UMaterialParameterCollectionInstance와 UWorld의 그 목록). 컬렉션 에셋의 기본값에서 시작하고,
// 바꾼 값은 이 World에만 있다. 에셋은 바뀌지 않는다.
//
// - 컬렉션은 AssetId로 가리킨다. 에셋이 아직 메모리에 없으면 읽는 동안 Get이 NotReady이고, Set은
//   적어 두었다가 읽은 뒤에 넣는다. 이미 상주했으면 첫 Use나 Set 안에서 바로 쓸 수 있다.
// - 이름은 자기 파라미터를 먼저 보고 base로 올라가며 찾는다. scalar와 vector는 따로다.
// - Get은 늘 그리는 값이다. 자식 컬렉션이 base override로 덮은 기본값도 본다.
// - 한 번 쓴 컬렉션의 값은 World가 끝날 때까지 남는다.
//
// 사용 예:
//   auto* collections = world.GetSubsystem<ParameterCollectionSubsystem>();
//   const Name fog = names.TryIntern("FogDensity").Value();
//   (void)collections->SetScalar(weather, fog, 0.4f);
//
//   // 값을 따라가는 쪽은 관찰자를 걸고 상태를 본다.
//   auto handle = collections->AddObserver(
//       weather, ParameterCollectionObserver::CreateRaw(this, &Follower::OnCollectionChanged));
//   auto state = collections->Use(weather);
//   ...
//   collections->RemoveObserver(handle.Value());   // 관찰자가 사라지기 전에
//
// 알림 함수 안에서 이 객체의 모든 함수를 부를 수 있다. World를 끝내는 것은 안 된다.
//
// 모듈 시작 때 World Subsystem 목록에 오른다(게임·편집·Tryout·미리보기 World). 쓰는 Subsystem은
// 의존으로 선언해 먼저 정리되게 한다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_WORLDINTEGRATION_API ParameterCollectionSubsystem final : public WorldSubsystem {
public:
    explicit ParameterCollectionSubsystem(Allocator& allocator) noexcept;
    ~ParameterCollectionSubsystem() override;

    ParameterCollectionSubsystem(const ParameterCollectionSubsystem&) = delete;
    ParameterCollectionSubsystem& operator=(const ParameterCollectionSubsystem&) = delete;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "ParameterCollections").
    static WorldSubsystemType Type() noexcept;

    // World가 에셋을 읽는 AssetManager에 묶는다(FindAssetManager). 없어도 성공이다.
    Result<void> Initialize(World& world) noexcept override;
    // 값과 관찰자를 모두 놓는다. 뒤에 온 읽기 결과는 버린다.
    void Deinitialize(World& world) noexcept override;

    // 엔진 Subsystem이 없는 호스트(도구·시험)가 manager를 묶는다. manager는 이 World보다 오래
    // 산다. 오류: 이미 다른 manager에 묶였으면 AlreadyExists.
    Result<void> BindManager(AssetManager& manager) noexcept;

    // 컬렉션을 쓰기 시작하고 지금 상태를 돌려준다. Unused와 Failed면 읽기 시작하고, 그 밖은
    // 그대로다. 상주한 에셋이면 이 안에서 Ready를 알린다.
    // 오류: null이면 InvalidArgument, AssetManager가 없으면 Unsupported, World가 끝난 뒤면
    // ShuttingDown(여기까지 상태는 그대로다). 에셋을 읽지 못하면 그 오류이고 상태는 Failed다.
    Result<ParameterCollectionState> Use(AssetId collection) noexcept;
    ParameterCollectionState State(AssetId collection) const noexcept;

    // 이 World의 값을 바꾼다. Unused면 읽기 시작한다. 이름이 같은 파라미터가 base와 자식에 모두
    // 있으면 함께 바꾼다. 비트까지 같은 값이면 알리지 않는다. 읽는 중이면 적어 두고 성공이며, 읽은
    // 뒤 없는 이름이나 다른 종류로 밝혀지면 Warning을 남기고 버린다.
    // 오류(값 그대로): Use의 오류, 빈 이름 InvalidArgument, AssetManager와 다른 pool의 이름
    // WrongContext, 없는 이름 NotFound, 다른 종류로만 있는 이름 TypeMismatch, Failed면 읽기의
    // 오류, 할당 실패.
    Result<void> SetScalar(AssetId collection, Name parameter, float value) noexcept;
    Result<void> SetVector(AssetId collection, Name parameter, const LinearColor& value) noexcept;

    // 지금 값이다. 읽기를 시작하지 않는다. 오류: Unused나 Loading이면 NotReady, 그 밖은 Set과 같다.
    Result<float> GetScalar(AssetId collection, Name parameter) const noexcept;
    Result<LinearColor> GetVector(AssetId collection, Name parameter) const noexcept;

    // 바꾼 값을 모두 지워 기본값으로 되돌린다(UE ForceReturnToDefaultValues). 읽는 중이거나 읽지
    // 못했으면 적어 둔 값을 지운다. 쓰지 않은 컬렉션이면 무동작이다. 오류: null InvalidArgument,
    // 할당 실패(값 그대로).
    Result<void> ResetValues(AssetId collection) noexcept;

    // 파라미터 이름이다. 깊은 base부터의 순서이고 겹치지 않는다. Reloaded 알림이나 World의 끝까지
    // 유효하다. 오류: GetScalar와 같다.
    Result<Span<const Name>> ScalarNames(AssetId collection) const noexcept;
    Result<Span<const Name>> VectorNames(AssetId collection) const noexcept;

    // 컬렉션의 알림을 받는다. 읽기를 시작하지 않는다. 이미 Ready면 지난 Ready를 다시 알리지
    // 않으므로 건 뒤에 State를 본다. 알림 안에서 걸면 다음 알림부터 받는다.
    // 오류: null 컬렉션이나 바인딩 없는 observer InvalidArgument, World가 끝난 뒤 ShuttingDown,
    // 할당 실패.
    Result<ParameterCollectionObserverHandle>
    AddObserver(AssetId collection, ParameterCollectionObserver observer) noexcept;
    // 등록을 뺀다. 알림 안에서 자기 자신을 빼도 된다. 없는 등록이면 무동작이다.
    void RemoveObserver(const ParameterCollectionObserverHandle& handle) noexcept;

    // 렌더 연결이 읽는 지금 값이다. 다음 Set·ResetValues나 Engine의 Pump까지만 유효하다
    // (알리지 않는 새 판도 값을 갈아 끼운다). 쥐고 있을 값은 바로 복사한다. 오류: GetScalar와
    // 같다.
    Result<ParameterCollectionConstants> Constants(AssetId collection) const noexcept;

    // 값을 읽은(Ready) 컬렉션마다 visit를 부른다. 순서는 정해지지 않는다. 값의 수명은 Constants와
    // 같고, visit 안에서 이 객체를 바꾸지 않는다.
    void ForEachConstants(void (*visit)(void* context, AssetId collection,
                                        const ParameterCollectionConstants& constants),
                          void* context) const noexcept;

    // 에디터에서 다시 저장한 컬렉션의 새 판을 요청한다(알림은 뒤의 Pump). 바꾼 값은 이름으로
    // 옮긴다. 렌더 연결이 프레임마다 부른다. 게임에서는 할 일이 없다.
    void RequestChangedCollections() noexcept;

private:
    struct Entry;

    // 읽기 결과가 사라진 객체를 부르지 않게 한다.
    struct Inbox {
        ParameterCollectionSubsystem* owner = nullptr;
    };

    Result<void> CheckUsable(AssetId collection) const noexcept;
    Result<void> CheckName(Name parameter) const noexcept;
    Result<Entry*> FindOrAdd(AssetId collection) noexcept;
    Entry* Find(AssetId collection) const noexcept;
    // Ready인 항목이다.
    Result<Entry*> FindReady(AssetId collection) const noexcept;
    Result<uint32> FindParameter(const Entry& entry, Name parameter, bool vector) const noexcept;

    // 읽기 시작한다. 상주한 에셋이면 Ready까지 간다. 알리지 않는다. 실패하면 부르는 쪽이 Fail을
    // 부른다.
    Result<void> Start(Entry& entry) noexcept;
    // 새 요청을 건다. 앞의 요청은 놓는다(그 결과는 순번이 달라 버린다).
    Result<void> RequestTicket(Entry& entry) noexcept;
    Result<void> Read(const AssetLease& lease, ParameterCollectionValues& out) noexcept;
    // 적어 둔 값까지 넣어 Ready로 만든다. 실패하면 항목은 그대로다.
    Result<void> Fill(Entry& entry, AssetLease&& lease) noexcept;
    // Ready인 항목을 새 판으로 바꾸고, 이름이나 값이 달라졌는지 돌려준다. 실패하면 그대로다.
    Result<bool> Replace(Entry& entry, AssetLease&& lease) noexcept;
    void KeepCurrentVersion(Entry& entry, ErrorCode error) noexcept;
    // Failed로 만들고, 다시 읽히기 전까지 한 번만 알린다.
    void Fail(Entry& entry, ErrorCode error) noexcept;
    void OnLoaded(AssetId collection, uint64 serial, Result<AssetLease> lease) noexcept;
    Result<void> Set(AssetId collection, Name parameter, bool vector,
                     const LinearColor& value) noexcept;
    Result<LinearColor> Get(AssetId collection, Name parameter, bool vector) const noexcept;
    void WarnDropped(AssetId collection, Name parameter, ErrorCode error) const noexcept;
    // 모든 이름을 알린다(Ready·Reloaded).
    void NotifyAll(Entry& entry, ParameterCollectionChangeKind kind) noexcept;

    Allocator& allocator_;
    AssetManager* manager_ = nullptr;
    SharedPtr<Inbox> inbox_;
    // 항목은 World가 끝날 때까지 지우지 않고 주소도 바뀌지 않는다(알림 안에서 다른 컬렉션을 더해도
    // 된다).
    HashMap<AssetId, UniquePtr<Entry>, SeededHash<AssetId>> entries_;
    uint64 lastSerial_ = 0;
    uint64 seenRefreshes_ = 0;
    bool recheck_ = false;
};

} // namespace rocks

// 다른 모듈(EnginePlume 등)이 GetSubsystem<ParameterCollectionSubsystem>()으로 찾는다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ParameterCollectionSubsystem, ROCKS_WORLDINTEGRATION_API)
