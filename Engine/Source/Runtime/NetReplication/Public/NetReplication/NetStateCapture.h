#pragma once

#include <Core/Memory/UniquePtr.h>
#include <NetBase/NetJobRunner.h>
#include <NetReplication/NetListTrim.h>
#include <NetReplication/NetReferenceIndex.h>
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
    uint32 shared = 0;    // 양자화한 필드 가운데 작업이 담은 것
    uint32 jobs = 0;      // 나눠 돈 작업
    uint32 batches = 0;   // 작업을 모아 돌린 횟수
    uint32 offered = 0;   // 나눠 맡길 수 있던 스레드. 부른 스레드도 센다
    NetJobTimes work{};   // 그 작업들에서 보낸 시간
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

    // 객체의 복제를 시작한다. 실패하면 등록되지 않는다(그 타입의 빈 pool은 남을 수 있다 —
    // NetStateStore::ReleaseEmptyPools). 오류: 이미 있으면 AlreadyExists,
    // 살아 있지 않으면 StaleHandle·Destroyed, 붙지 않았으면 InvalidArgument, schema를 만들 수
    // 없으면 NetSchemaCache::Find의 오류, OutOfMemory.
    //
    // as가 null이 아니면 object의 타입 대신 그것이 물려받은 이 타입의 schema로 담는다. as에 없는
    // 복제 필드가 있거나 물려받지 않았으면 InvalidArgument, as가 등록되지 않았으면 NotFound다.
    ROCKS_NETREPLICATION_API Result<NetStateRef> Add(ObjectHandle object, NetStateOrigin origin,
                                                     const NetValueContext& context,
                                                     TypeId as = {}) noexcept;

    // 복제를 끝내고 상태를 버린다. 없는 객체면 아무것도 하지 않는다. 회수되는 객체는 스스로 빠진다.
    ROCKS_NETREPLICATION_API void Remove(ObjectHandle object) noexcept;

    // 지금 값을 담는다. Changed에는 들지 않는다. 처음 상태조차 다 담지 못했으면(담기 전에 파괴
    // 요청됐거나 메모리가 없다) 빼고(LostCount) 거짓을 돌려준다. Finish 앞에 부른다. 그러지 않으면
    // 받는 쪽에 객체에 없던 값이 간다. revision의 규칙은 Finish와 같다.
    ROCKS_NETREPLICATION_API bool CaptureNow(ObjectHandle object, uint32 revision,
                                             const NetValueContext& context) noexcept;

    // 마지막 값을 담고 등록을 푼다. 상태는 저장소에 남고 부른 쪽이 NetStateStore::Remove로 버린다.
    // 바뀐 필드의 순번은 revision이다(지난 Capture의 순번보다 커야 한다). 이미 파괴 요청된
    // 객체면 전에 담은 값이 남는다. 없는 객체면 IsValid()가 거짓이다. unread가 null이 아니면
    // 바뀌었는데 다 담지 못한 필드를 채운다.
    ROCKS_NETREPLICATION_API NetStateRef Finish(ObjectHandle object, uint32 revision,
                                                const NetValueContext& context,
                                                NetFieldMask* unread = nullptr) noexcept;

    // 없으면 IsValid()가 거짓이다. 핫 리로드로 타입이 바뀐 객체는 자리가 달라진다.
    ROCKS_NETREPLICATION_API NetStateRef Find(ObjectHandle object) const noexcept;

    // 이 Registry 자리의 객체를 담고 있는지다. 회수된 객체의 자리는 다른 객체가 다시 쓴다.
    ROCKS_NETREPLICATION_API bool IsSlotUsed(uint32 slot) const noexcept;

    // 모든 필드를 다음 패스에 다시 양자화하게 한다.
    ROCKS_NETREPLICATION_API void MarkAllDirty(ObjectHandle object) noexcept;

    // object를 가리키는 필드를 모두 다음 패스에 다시 양자화하게 한다. object의 번호가 생기거나
    // 없어졌을 때 부른다.
    ROCKS_NETREPLICATION_API void MarkUsers(ObjectHandle object) noexcept;

    // dirty 필드를 양자화하고 값이 바뀐 필드에 revision을 적는다. revision은 부를 때마다 커야 하고
    // 0과 NetRevisionPending은 쓸 수 없다. 파괴 요청된 객체는 건너뛴다(마지막 상태가 남는다).
    // 처음 상태를 담기 전이었으면 뺀다(LostCount).
    // 양자화를 거절한 필드(상한을 넘은 문자열 등)는 이전 상태가 남고 값이 다시 쓰일 때까지 두며,
    // 메모리가 없어 실패한 필드는 dirty로 남아 다음 패스에 다시 한다.
    //
    // jobs를 주면 숫자와 변환처럼 평범한 필드를 나눠 양자화한다. 참조나 이름이 든 필드도 나누되,
    // 번호의 표나 가리키는 대상의 기록을 고쳐야 하면 이 스레드가 한다. 결과는 같다. 주지 않으면 이
    // 스레드가 모두 한다(Docs/Design/GameNetworking 7.37절). 도는 동안 표시하거나 더하거나 빼면
    // Fatal이다. NetReferenceCodec 안에서 그러면 안 된다.
    //
    // 오류: 잘못된 revision이면 InvalidArgument, 바뀐 객체의 목록이나 작업의 자리를 하나도 잡지
    // 못하면 OutOfMemory. 둘 다 아무것도 하지 않았다. 객체를 읽을 수 없으면(다른 스레드 등)
    // Registry의 오류이고, 그때까지 한 것은 Changed에 있다.
    ROCKS_NETREPLICATION_API Result<NetCaptureResult>
    Capture(uint32 revision, const NetValueContext& context, NetJobRunner* jobs = nullptr) noexcept;

    // 마지막 Capture가 한 일이다. 도중에 오류로 끝났으면 그때까지의 것이다.
    const NetCaptureResult& LastResult() const noexcept {
        return last_;
    }

    // 작업 하나가 맡는 객체와 한 번에 모아 돌리는 작업의 수를 줄인다. 1부터 기본값까지로 자른다.
    // 결과는 같다. 시험이 적은 객체로 작업과 묶음의 경계를 본다.
    ROCKS_NETREPLICATION_API void LimitBatches(uint32 objects, uint32 jobs) noexcept;

    // 작업의 자리와 목록이 쓰는 byte 수다.
    ROCKS_NETREPLICATION_API usize MemoryBytes() const noexcept;

    // 마지막 Capture에서 생기거나 값이 바뀐 객체다. 그 뒤에 빠지거나 회수된 객체는 여기서도 빠진다.
    // 다음 Capture, 추가, 제거, 회수 가운데 먼저 오는 것까지 유효하다.
    Span<const NetStateRef> Changed() const noexcept {
        return changed_.View();
    }

    // 표시 없이 바뀐 필드를 찾는다(개발 도구 — net.debug.verify_dirty). 등록 객체의 1/portion을
    // 살피고 다음 호출은 그 뒤를 잇는다. Capture 다음에 부른다. 찾으면 타입의 필드마다 한 번 오류를
    // 남기고 net.repl.missed_dirty에 더한다. 상태도 dirty도 바꾸지 않으므로 다음에도 다시 찾는다.
    // 결과는 찾은 수다.
    //
    // 양자화한 값으로 비교하므로 정밀도보다 작은 차이는 찾지 못한다. dirty로 남은 필드, 첫 패스를
    // 기다리거나 파괴 요청된 객체, 양자화할 수 없는 값은 건너뛴다. 오류: portion이 0이면
    // InvalidArgument, 객체를 읽을 수 없으면 Registry의 오류.
    //
    // 사용 예:
    //   (void)capture.VerifyDirty(60, context); // 60 tick에 한 바퀴
    ROCKS_NETREPLICATION_API Result<uint32> VerifyDirty(uint32 portion,
                                                        const NetValueContext& context) noexcept;

    // 이 객체에서 표시 없이 바뀐 필드다(VerifyDirty와 같은 판정). 세지도 알리지도 않는다. 읽을 수
    // 없는 객체면 비어 있다.
    ROCKS_NETREPLICATION_API NetFieldMask
    UnmarkedFields(NetStateRef ref, const NetValueContext& context) const noexcept;

    // 이 상태의 필드 가운데 등록하지 않은 객체를 가리켜 null이 된 것이다.
    ROCKS_NETREPLICATION_API NetFieldMask FieldsWithoutTarget(NetStateRef ref) const noexcept;

    // 등록하지 않은 객체를 가리키는 필드 가운데 앞서 부를 때에도 그 객체를 가리키던 것마다
    // visit(NetStateRef, uint32 field, uint64 target)를 부른다. target은
    // NetReferenceTarget::KeyOf다. 안에서 이것을 바꾸지 않는다.
    template <class Visitor>
    void VisitLastingMissing(Visitor&& visit) noexcept {
        uses_.VisitLastingMissing([&](const NetReferenceUser& user, uint64 target) noexcept {
            visit(user.state, user.field, target);
        });
    }

    // 가리킬 수 없어 null이 된 필드마다 묻는다. canName(ObjectHandle target)이 참이면 그 필드를
    // 다시 읽게 표시한다. 안에서 이것을 바꾸지 않는다.
    template <class CanName>
    void MarkMissing(CanName&& canName) noexcept {
        RequireNotCapturing();
        uses_.VisitMissing([&](const NetReferenceUser& user, uint64 target) noexcept {
            if (canName(TargetOf(target))) {
                MarkUser(user);
            }
        });
    }

    // 빼지 않았는데 상태를 잃은 객체의 수다: 회수되었거나, 처음 상태를 담기 전에 파괴
    // 요청됐거나, 타입을 다시 읽지 못했거나, CaptureNow가 메모리가 없어 처음 상태를 다 담지 못했다.
    // 늘기만 한다. 커졌으면 등록한 쪽이 Find로 없어진 것을 찾아 정리한다.
    uint32 LostCount() const noexcept {
        return lostCount_;
    }

private:
    struct Job;
    struct PlainResult;

    static constexpr uint32 MaxBatchJobs = 64;

    // NetReferenceTarget::KeyOf와 짝이다.
    ROCKS_NETREPLICATION_API ObjectHandle TargetOf(uint64 target) const noexcept;
    ROCKS_NETREPLICATION_API void MarkUser(const NetReferenceUser& user) noexcept;
    void OnNetFieldDirty(ObjectHandle object, uint32 field) noexcept override;
    void OnNetObjectReclaimed(ObjectHandle object) noexcept override;
    void OnNetTypeReplaced(ObjectHandle object) noexcept override;

    Result<SharedPtr<const NetTypeSchema>> SchemaOf(ObjectHandle object, TypeId as) noexcept;
    Result<void> CaptureBaseline(NetStateRef ref, const NetValueContext& context) noexcept;
    // dirty 객체 count개를 담을 작업의 자리를 잡는다. 모자라도 하나라도 있으면 성공이다.
    Result<void> TryReserveJobs(usize count) noexcept;
    // 작업이 맡은 객체를 한 번에 빌린다. 오류: 객체를 읽을 수 없으면 Registry의 오류이고 하나도
    // 빌리지 않았다. 없어진 것은 오류가 아니다.
    Result<void> Borrow(Job& job) noexcept;
    // 빌려 둔 앞의 count개 작업을 담고 돌려준다.
    void CaptureBatch(usize count, const NetValueContext& context, NetJobRunner& runner,
                      NetCaptureResult& result) noexcept;
    // 평범한 필드를 상태에 담고 결과를 job에 적는다. 여러 스레드가 서로 다른 job으로 함께 부른다.
    // known은 읽기만 한다.
    void QuantizePlain(Job& job, const NetReferenceCodec* known) const noexcept;
    // 생겼거나 값이 바뀌었는지를 돌려준다. plain에 이미 담은 것이 있으면 그 결과를 쓴다.
    bool CaptureObject(NetStateRef ref, const Object& object, const PlainResult& plain,
                       const NetValueContext& context, NetCaptureResult& result) noexcept;
    // 필드 하나를 양자화하고 그것이 가리키는 대상을 적는다. 적지 못하면 recorded가 거짓이고 그
    // 필드는 다음에 다시 해야 한다. 바뀌었으면 units에 바뀐 단위를 적는다(NetSchema::Quantize).
    Result<bool> QuantizeField(NetStateRef ref, const Object& object, usize field,
                               NetValueContext& context, bool& recorded, uint64& units) noexcept;
    // 표시된 필드를 다시 읽는다. 있는 객체에서 읽지 못한 것이 있으면 거짓이다.
    bool Reread(NetStateRef ref, uint32 revision, const NetValueContext& context) noexcept;
    // 처음 상태를 담지 못한 채 없어졌으면 뺀다.
    bool DropIfLost(ObjectHandle object) noexcept;
    void Discard(NetStateRef ref) noexcept;
    // 지금 값이 상태와 다른데 표시가 없는 필드다.
    NetFieldMask FindUnmarked(NetStateRef ref, const Object& object,
                              const NetValueContext& context) const noexcept;
    uint32 VerifyObject(NetStateRef ref, const Object& object,
                        const NetValueContext& context) noexcept;
    void DropChanged(NetStateRef ref) noexcept;
    void Forget(ObjectHandle object, NetStateRef ref) noexcept;
    void Detach(ObjectHandle object) noexcept;
    // Capture가 도는 동안이면 Fatal이다. 담은 뒤에 선 표시는 조용히 사라질 수 있다.
    ROCKS_NETREPLICATION_API void RequireNotCapturing() const noexcept;

    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetSchemaCache* schemas_;
    NetStateStore* store_;
    // Registry 슬롯 번호로 찾는 자리다. 세대는 store의 Object와 비교한다.
    Array<NetStateRef> refs_;
    Array<NetStateRef> changed_;
    NetListTrim changedTrim_;
    NetReferenceIndex uses_;
    // 지금 양자화하는 필드의 대상이다.
    Array<NetReferenceTarget> targets_;
    // Capture가 쓰는 작업의 자리다. 늘기만 하고 MaxBatchJobs를 넘지 않는다.
    Array<UniquePtr<Job>> jobs_;
    uint32 jobObjects_ = 0;
    uint32 batchJobs_ = MaxBatchJobs;
    NetCaptureResult last_;
    bool capturing_ = false;
    uint32 lastRevision_ = 0;
    uint32 lostCount_ = 0;
    // VerifyDirty가 다음에 볼 refs_의 자리다.
    usize verifyNext_ = 0;
};

} // namespace rocks::net
