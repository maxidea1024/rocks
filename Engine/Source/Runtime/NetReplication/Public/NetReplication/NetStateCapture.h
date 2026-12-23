#pragma once

#include <NetReplication/NetStateStore.h>
#include <Object/NetDirtySink.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {
class ObjectRegistry;
} // namespace rocks

namespace rocks::net {

// 객체를 등록할 때 지금 값을 어떻게 보는지다.
enum class NetStateOrigin : uint8 {
    Spawned,  // 실행 중에 생겼다. 모든 필드가 첫 패스에서 바뀐 것이 된다
    Baseline, // 레벨에 배치돼 받는 쪽도 같은 값을 갖고 있다. 지금 값이 순번 0이다
};

struct NetCaptureResult {
    uint32 objects = 0;   // 살핀 객체
    uint32 fields = 0;    // 양자화한 필드
    uint32 unchanged = 0; // 그 가운데 상태가 그대로인 필드
    uint32 deferred = 0;  // 메모리가 없어 다음 패스로 미룬 필드
};

// 권한 쪽 객체의 값을 NetStateStore로 옮긴다(Docs/Design/GameNetworking 6.4·6.16절). 등록한 객체의
// 복제 필드가 쓰이면 dirty로 표시해 두고, Capture가 그 필드만 양자화한다.
//
// Registry의 소유 스레드에서만 쓴다. Registry에 이것을 하나만 걸 수 있다. store와 schemas는
// 이것보다 오래 살아야 한다. Registry가 먼저 없어져도 된다.
//
// 사용 예:
//   NetStateCapture capture(registry, access, schemas, store);
//   if (auto attached = capture.TryAttach(); !attached) { return attached; }
//   capture.Add(actor, NetStateOrigin::Spawned, context);
//   ...
//   // 송신 패스마다
//   auto captured = capture.Capture(++revision, context);
//   for (const NetStateRef ref : capture.Changed()) { ... }
class NetStateCapture final : private NetDirtySink {
public:
    ROCKS_NETREPLICATION_API NetStateCapture(ObjectRegistry& registry,
                                             const ObjectAccessContext& access,
                                             NetSchemaCache& schemas,
                                             NetStateStore& store) noexcept;
    // 남은 객체를 모두 빼고 Registry에서 떨어진다.
    ROCKS_NETREPLICATION_API ~NetStateCapture();

    // 오류는 ObjectRegistry::SetNetDirtySink와 같다.
    ROCKS_NETREPLICATION_API Result<void> TryAttach() noexcept;

    // 객체의 복제를 시작한다. 실패하면 아무것도 바뀌지 않는다. 오류: 이미 있으면 AlreadyExists,
    // 살아 있지 않으면 StaleHandle·Destroyed, 붙지 않았으면 InvalidArgument, schema를 만들 수
    // 없으면 NetSchemaCache::Find의 오류, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<NetStateRef> Add(ObjectHandle object, NetStateOrigin origin,
                                                     const NetValueContext& context) noexcept;

    // 복제를 끝내고 상태를 버린다. 없는 객체면 아무것도 하지 않는다. 회수되는 객체는 스스로 빠진다.
    ROCKS_NETREPLICATION_API void Remove(ObjectHandle object) noexcept;

    // 없으면 IsValid()가 거짓이다. 핫 리로드로 타입이 바뀐 객체는 자리가 달라진다.
    ROCKS_NETREPLICATION_API NetStateRef Find(ObjectHandle object) const noexcept;

    // 모든 필드를 다음 패스에 다시 양자화하게 한다.
    ROCKS_NETREPLICATION_API void MarkAllDirty(ObjectHandle object) noexcept;

    // dirty 필드를 양자화하고 값이 바뀐 필드에 revision을 적는다. revision은 부를 때마다 커야 하고
    // 0과 NetRevisionPending은 쓸 수 없다. 파괴 요청된 객체는 건너뛴다(마지막 상태가 남는다).
    // 양자화를 거절한 필드(상한을 넘은 문자열 등)는 이전 상태가 남고 값이 다시 쓰일 때까지 두며,
    // 메모리가 없어 실패한 필드는 dirty로 남아 다음 패스에 다시 한다.
    //
    // 오류: 잘못된 revision이면 InvalidArgument, 바뀐 객체의 목록을 잡지 못하면 OutOfMemory. 둘 다
    // 아무것도 하지 않았다. 객체를 읽을 수 없으면(다른 스레드 등) Registry의 오류이고, 그때까지 한
    // 것은 Changed에 있다.
    ROCKS_NETREPLICATION_API Result<NetCaptureResult>
    Capture(uint32 revision, const NetValueContext& context) noexcept;

    // 마지막 Capture에서 생기거나 값이 바뀐 객체다. 다음 Capture까지 유효하지만, 그 사이에 뺀
    // 객체의 자리가 들어 있을 수 있다(NetStateStore::Contains).
    Span<const NetStateRef> Changed() const noexcept {
        return changed_.View();
    }

private:
    void OnNetFieldDirty(ObjectHandle object, uint32 field) noexcept override;
    void OnNetObjectReclaimed(ObjectHandle object) noexcept override;
    void OnNetTypeReplaced(ObjectHandle object) noexcept override;

    Result<SharedPtr<const NetTypeSchema>> SchemaOf(ObjectHandle object) noexcept;
    Result<void> CaptureBaseline(NetStateRef ref, const NetValueContext& context) noexcept;
    void CaptureObject(NetStateRef ref, const Object& object, uint32 revision,
                       const NetValueContext& context, NetCaptureResult& result) noexcept;
    void Forget(ObjectHandle object, NetStateRef ref) noexcept;

    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetSchemaCache* schemas_;
    NetStateStore* store_;
    // Registry 슬롯 번호로 찾는 자리다. 세대는 store의 Object와 비교한다.
    Array<NetStateRef> refs_;
    Array<NetStateRef> changed_;
    uint32 lastRevision_ = 0;
};

} // namespace rocks::net
