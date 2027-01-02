#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <Platform/Sync.h>
#include <RenderBase/PipelineFailureText.h>
#include <RenderBase/PipelinePriority.h>
#include <RenderBase/PipelineReadiness.h>
#include <RenderBase/PipelineShaders.h>
#include <RenderBase/PipelineStateId.h>
#include <RenderBase/PipelineTicket.h>
#include <RenderBase/ShaderSet.h>

// 파이프라인 캐시(Docs/Design/RenderBase 9.7절 RB4의 SH2분, UE PipelineStateCache 대응)다.
// 그래픽 키는 VS·PS 코드의 해시와 고정 기능 상태 전체(정점 배치·출력 형식·블렌드·깊이·래스터·
// 그리기별 상수 크기·slot 이름 표)다. compute 키는 CS 코드의 해시·그리기별 상수 크기·slot 이름
// 표다(Docs/Design/RenderBase 4.4절 "GX3·GX4 compute 연결 설계" (1)). 두 키는 종류 표지로 나뉜다.
// 키가 같으면 같은 장치 파이프라인을 돌려준다. 그래픽은 만들기 전에 VS·PS 단계 사이 연결을
// 검사한다(ShaderCore CheckShaderStageLink, ShaderSystem SSD37).
//
// 키가 집합이 아니라 코드의 내용이므로(Docs/Design/PipelinePrewarm 5.2절 PPD7), 머티리얼 하나를
// 다시 컴파일해 집합이 바뀌어도 코드가 같은 파이프라인은 그대로 남는다. 집합을 바꿀 때
// ReplaceSet을, 집합을 없앨 때 RetireSet을 부른다.
//
// 드라이버가 파이프라인을 만드는 동안에는 캐시의 잠금을 놓는다. 같은 키를 두 스레드가 함께 청하면
// 한쪽만 만들고 다른 쪽은 끝나기를 기다린다. 집합의 lease는 만드는 동안만 잡는다.
//
// 사용 예:
//   render::PipelineCache cache(allocator, device);
//   render::GraphicsPipelineRequest request;
//   request.set = &set;
//   request.vertexEntry = vertex.Entry();
//   request.pixelEntry = pixel.Entry();
//   request.state.colorFormats[0] = PixelFormat::RGBA8Unorm;
//   auto pipeline = cache.FindOrCreate(request);   // 두 번째 호출은 적중
//
// 사용 예(같은 상태로 여러 번 그리기 — 상태를 한 번만 등록한다):
//   const auto state = cache.AddState(request.state);
//   ...
//   auto pipeline = cache.FindOrCreate(PipelineShaders{&set, vertex.Entry(), pixel.Entry()},
//                                      state.Value());
//
// 사용 예(compute):
//   render::ComputePipelineRequest compute;
//   compute.set = &set;
//   compute.computeEntry = reduce.Entry();          // TypedShader<ReduceCS>::Find(set)
//   auto pipeline = cache.FindOrCreate(compute);
//
// 미리 만들기(Docs/Design/PipelinePrewarm 5.3절)는 PipelineCompiler를 받은 캐시만 한다.
//
// 사용 예(미리 만들기):
//   render::PipelineCache cache(allocator, device, compiler);
//   auto ticket = cache.Request(request, render::PipelinePriority::Required);
//   ...
//   // 프레임 경계에서. 번호가 그대로면 물어볼 것이 없다.
//   if (const uint64 changes = cache.Collect(); changes != seen) {
//       seen = changes;
//       if (cache.Readiness(ticket.Value()) == render::PipelineReadiness::Ready) { Show(object); }
//   }
namespace rocks::platform {
class Thread;
}

namespace rocks::render {

class PipelineCompiler;
class RemovedPipelines;
struct PipelineCacheEntry;
struct PipelineCacheKey;
struct PipelineCacheUser;
struct PipelineMakeResult;
class PipelineStateTable;
struct PipelineWork;

// 그래픽 파이프라인 요청이다. state의 셰이더 handle 칸은 무시한다(캐시가 집합에서 채운다).
// state의 정점 배치 Span은 호출 동안만 유효하면 된다(키에 복사한다). pixelSet은 PS를 찾을 집합이고
// null이면 set이다 — 머티리얼 VS(Project 집합)와 엔진 PS(엔진 집합)를 잇는 머티리얼 depth pass가
// 쓴다(Docs/Design/Renderer 23.5절 개정 33). 어느 쪽 집합을 Retire해도 이 쌍으로 쓰던 항목이 함께
// Retire된다.
struct GraphicsPipelineRequest {
    ShaderSet* set = nullptr;
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntry = NoShaderSetEntry;
    ShaderSet* pixelSet = nullptr;
    graphics::PipelineDesc state;
};

// compute 파이프라인 요청이다. slot 이름과 상수 크기는 캐시가 셰이더의 바인딩 layout에서 만든다
// (ComputePipelineState.h의 FillComputeState — Docs/Design/PipelinePrewarm 5b.2a절). 자원을 묶는
// 쪽도 같은 헤더에서 slot을 얻는다.
struct ComputePipelineRequest {
    ShaderSet* set = nullptr;
    uint32 computeEntry = NoShaderSetEntry;
};

// 등록한 상태가 이보다 많으면 그리기마다 다른 값을 상태에 넣고 있을 것이다.
inline constexpr usize ManyPipelineStates = 4096;

class ROCKS_RENDERBASE_API PipelineCache {
public:
    // compiler를 주면 미리 만들 수 있다. 캐시보다 오래 산다. 주지 않으면 Request가 Unsupported이고
    // 나머지는 같다.
    PipelineCache(Allocator& allocator, graphics::Device& device,
                  PipelineCompiler* compiler = nullptr) noexcept;
    ~PipelineCache() noexcept;
    PipelineCache(const PipelineCache&) = delete;
    PipelineCache& operator=(const PipelineCache&) = delete;

    // 키가 같은 항목이 있으면 그 파이프라인(적중), 없으면 장치 셰이더(첫 사용 생성)와 장치
    // 파이프라인을 만들어 담는다(미적중). 스레드 안전(장치 생성 규칙은 호출자가 지킨다). 실패:
    // 집합 없음·항목 번호 밖·단계가 VS·PS가 아님 InvalidArgument, VS·PS 연결 위반 InvalidArgument,
    // 집합 Ready 아님 NotReady·Retire됨 Destroyed, 장치 셰이더·파이프라인 생성 실패는 그 오류.
    // 까닭의 문구는 LastFailure다.
    //
    // 미리 만들어 달라고 한 것이 아직 차례를 기다리면 이 스레드가 바로 만들고, 만드는 중이면
    // 끝나기를 기다린다.
    //
    // 장치가 거절한 것은 기억해 두고 다음부터는 장치를 부르지 않고 같은 오류를 돌려준다(적중으로
    // 세지 않는다). 셰이더 코드가 바뀌면 키가 달라져 다시 만든다. 나중에 저절로 풀릴 수 있는 실패
    // (OutOfMemory, 장치 손실이나 집합 회수의 Destroyed)는 기억하지 않는다.
    //
    // Retire한 집합으로 청해도 전부터 그 집합으로 쓰던 파이프라인은 돌려준다. 쓰는 쪽이 새 집합으로
    // 옮기지 못했을 때 이미 만든 것으로 계속 그리기 위해서다. ReplaceSet이나 RetireSet으로 놓은
    // 뒤에는 Destroyed다. 집합은 아직 파괴되지 않았어야 한다(쓰는 쪽이 lease를 쥔다).
    Result<graphics::PipelineHandle> FindOrCreate(const GraphicsPipelineRequest& request) noexcept;

    // 고정 기능 상태를 등록하고 번호를 준다. 내용이 같으면 같은 번호다. state가 가리키는 정점
    // 배치와 이름은 베끼므로 호출 동안만 유효하면 되고, 셰이더 handle 칸과 compile은 무시한다.
    // 등록한 상태는 캐시가 사라질 때까지 남으므로 그리기마다 값이 달라지는 것을 넣지 않는다.
    // 가짓수가 ManyPipelineStates를 넘으면 Warning을 한 번 남긴다. 스레드 안전하다. 실패는
    // OutOfMemory다.
    Result<PipelineStateId> AddState(const graphics::PipelineDesc& state) noexcept;

    // 등록한 상태로 찾는다. 규칙은 위와 같다. 상태를 다시 읽지 않고, 있는 것을 찾으면 할당하지
    // 않는다. 이 캐시가 준 번호가 아니면 InvalidArgument다.
    Result<graphics::PipelineHandle> FindOrCreate(const PipelineShaders& shaders,
                                                  PipelineStateId state) noexcept;

    // compute 판이다. 규칙은 위와 같고 단계 검사는 CS 하나다(단계 사이 연결 검사는 없다). 실패:
    // 집합 없음·항목 번호 밖·단계가 CS가 아님 InvalidArgument, 집합 Ready 아님 NotReady·Retire됨
    // Destroyed, 셰이더의 자원이 slot보다 많음 CapacityExceeded, 장치 셰이더·파이프라인 생성 실패는
    // 그 오류(Device::CreateComputePipeline). 코드의 해시가 바인딩 layout까지 덮으므로 키는 코드
    // 하나다.
    Result<graphics::PipelineHandle> FindOrCreate(const ComputePipelineRequest& request) noexcept;

    // 미리 만들어 달라고 한다. 기다리지 않는다. 같은 것이 이미 있으면 그 번호를 주고, 더 급한
    // 차례로 청하면 앞으로 옮긴다. 정점 배치와 slot 이름은 베끼므로 호출 동안만 유효하면 된다.
    //
    // 실패하면 요청이 남지 않는다. 부르는 쪽은 그릴 때 FindOrCreate로 만든다: 컴파일러가 없거나,
    // 장치나 설정이 미리 만들기를 하지 않음 Unsupported, 컴파일러가 닫힘 Destroyed, 메모리 부족
    // OutOfMemory. 요청 자체의 잘못은 FindOrCreate와 같다.
    Result<PipelineTicket> Request(const GraphicsPipelineRequest& request,
                                   PipelinePriority priority) noexcept;
    Result<PipelineTicket> Request(const ComputePipelineRequest& request,
                                   PipelinePriority priority) noexcept;

    // 요청한 것의 지금 상태다. 아무 스레드에서나 부른다. 많은 것을 기다린다면 Collect의 번호가 바뀐
    // 프레임에만 묻는다.
    PipelineReadiness Readiness(PipelineTicket ticket) const noexcept;

    // 만드는 동안 쓰는 집합이 사라진 파이프라인을 회수하고 변화 번호를 돌려준다. 어느 번호든
    // Readiness의 답이 바뀌면(끝남, 실패, 지워짐) 커진다. 프레임 경계에서 소유 스레드가 부른다.
    uint64 Collect() noexcept;

    // 기억한 실패를 지운다. 다음에 청하면 다시 만들어 본다. 그 번호들은 Missing이 된다.
    void ForgetFailures() noexcept;

    // 집합 previous를 next로 바꾼다. previous의 코드(VS든 PS든)로 쓰던 항목 가운데 next에 같은
    // 코드가 있는 것은 next의 것으로 남기고, 나머지는 장치에 Retire한다. 다른 집합도 쓰는 항목은
    // 남는다. 다른 스레드가 만드는 중인 항목은 기다리지 않고 버림으로 표시한다. 차례를 기다리는
    // 요청은 next의 같은 셰이더로 옮기고(번호와 차례가 그대로다), 코드가 바뀌었으면 지운다. 소유
    // 스레드에서 부른다. 그 뒤로는 previous로 청하지 않는다. next는 Ready여야 하며(아니면
    // RetireSet과 같다) 두 집합은 이 호출 동안만 살아 있으면 된다.
    void ReplaceSet(const ShaderSet& previous, ShaderSet& next) noexcept;

    // 집합 set을 없앤다. 이 집합만 쓰던 항목(VS 집합이든 PS 집합이든)을 모두 장치에 Retire한다.
    // 소유 스레드에서 부른다.
    void RetireSet(const ShaderSet& set) noexcept;

    // 모든 항목을 Retire한다(파괴자도 부른다). 다른 스레드가 만드는 중인 항목이 있으면 끝나기를
    // 기다린다. 차례를 기다리는 요청은 만들지 않고 지운다. 같은 컴파일러를 쓰는 다른 캐시의 일은
    // 기다리지 않는다. 소유 스레드에서 부른다.
    void Clear() noexcept;

    uint64 Hits() const noexcept;
    uint64 Misses() const noexcept;
    // 다른 스레드가 만드는 중인 항목이 끝나기를 기다린 횟수다(같은 것을 청했거나 Clear).
    uint64 Waits() const noexcept;
    // 쓸 수 있는 파이프라인의 수다(만드는 중이거나 실패한 것, 만드는 동안 버려진 것은
    // 세지 않는다).
    usize Size() const noexcept;
    // 기억해 둔 실패의 수다.
    usize FailedCount() const noexcept;

    // 등록한 상태의 수다.
    usize StateCount() const noexcept;

    // 마지막 FindOrCreate나 Request가 실패한 까닭의 영어 문구다(장치가 남긴 문구나 연결 검사의
    // 까닭). 성공했으면 비어 있다. 여러 스레드가 함께 쓰는 캐시에서는 다른 스레드의 것일 수 있다.
    PipelineFailureText LastFailure() const noexcept;

private:
    friend class PipelineCompiler;

    // 찾기 표의 키다. 항목이 가진 키를 빌린다.
    struct KeyView {
        explicit KeyView(const PipelineCacheKey& source) noexcept;

        bool operator==(const KeyView& other) const noexcept;

        const PipelineCacheKey* key = nullptr;
        uint64 hash = 0;
    };

    struct KeyViewHash {
        uint64 operator()(const KeyView& key) const noexcept {
            return key.hash;
        }
    };

    // 요청의 셰이더를 검사하고 키의 코드를 채운다. 실패하면 까닭을 적는다. 그래픽은 그 뒤에
    // UseState로 상태를 정한다.
    Result<void> BuildWork(const PipelineShaders& shaders, PipelineWork& work,
                           PipelineCacheKey& key) noexcept;
    Result<void> BuildWork(const ComputePipelineRequest& request, PipelineWork& work,
                           PipelineCacheKey& key) noexcept;
    Result<void> BuildWork(const GraphicsPipelineRequest& request, PipelineWork& work,
                           PipelineCacheKey& key) noexcept;
    static void UseState(const PipelineStateRecord& state, PipelineWork& work,
                         PipelineCacheKey& key) noexcept;
    Result<const PipelineStateRecord*> StoreState(const graphics::PipelineDesc& state) noexcept;
    Result<graphics::PipelineHandle> FindOrMake(const PipelineWork& work,
                                                const PipelineCacheKey& key) noexcept;
    // 컴파일러가 요청을 받을 수 있는가다. 잠금 밖에서 부른다.
    Result<void> PrepareRequest() noexcept;
    Result<PipelineTicket> Enqueue(const PipelineWork& work, const PipelineCacheKey& key,
                                   PipelinePriority priority) noexcept;

    // 아래는 모두 gate_를 쥐고 부른다.
    // 까닭을 적고 error를 돌려준다.
    ErrorCode RefuseLocked(ErrorCode error, StringView reason) noexcept;
    PipelineCacheEntry* FindLocked(const PipelineCacheKey& key) const noexcept;
    // 만드는 중인 새 항목을 표에 넣는다.
    Result<PipelineCacheEntry*> AddLocked(const PipelineCacheKey& key,
                                          const PipelineCacheUser& user) noexcept;
    // 이미 있는 항목의 쓰는 쪽에 user를 더한다.
    Result<void> AddUserLocked(PipelineCacheEntry& entry, const PipelineCacheUser& user) noexcept;
    // 항목을 표와 목록과 큐에서 빼 removed에 넘긴다.
    void RemoveLocked(PipelineCacheEntry& entry, RemovedPipelines& removed) noexcept;
    // 만드는 중인 항목이 끝나기를 기다린다. 작업 스레드가 만들고 있으면 우선순위를 올린다. 돌아오면
    // 항목이 사라졌을 수 있다.
    void WaitLocked(PipelineCacheEntry& entry) noexcept;
    // 만든 결과를 항목에 적고 기다리는 쪽을 깨운다. 실패를 기억하지 않을 것이면 항목을 지운다.
    void SettleLocked(PipelineCacheEntry& entry, const PipelineMakeResult& made,
                      RemovedPipelines& removed) noexcept;
    void ForgetFailuresLocked(RemovedPipelines& removed) noexcept;
    // 작업 스레드가 부른다. 만드는 동안 잠금을 놓는다.
    void CompileQueued(PipelineCacheEntry& entry, platform::Thread& thread, bool lowersPriority,
                       PipelineMakeResult& made, RemovedPipelines& removed) noexcept;
    // ReplaceSet과 RetireSet의 본체다. next가 null이면 남기지 않는다.
    void DropUsers(const ShaderSet& previous, ShaderSet* next) noexcept;

    Allocator& allocator_;
    graphics::Device& device_;
    PipelineCompiler* compiler_ = nullptr;
    // 컴파일러가 없을 때의 잠금이다.
    mutable platform::Mutex ownGate_;
    // 컴파일러의 잠금이나 ownGate_다.
    platform::Mutex& gate_;
    // 만드는 중이던 항목이 끝날 때마다 알린다.
    platform::ConditionVariable finished_;
    Array<UniquePtr<PipelineCacheEntry>> entries_;
    HashMap<KeyView, PipelineCacheEntry*, KeyViewHash> index_;
    HashMap<uint64, PipelineCacheEntry*> serials_;
    // 같은 컴파일러를 쓰는 캐시의 목록이다(PipelineCompiler::caches_).
    PipelineCache* previousAttached_ = nullptr;
    PipelineCache* nextAttached_ = nullptr;
    uint64 lastSerial_ = 0;
    uint64 changes_ = 0;
    uint64 hits_ = 0;
    uint64 misses_ = 0;
    uint64 waits_ = 0;
    // 쓰는 집합이 없는 채로 만들기가 끝난 항목이 있는가다(Collect가 회수한다).
    bool abandoned_ = false;
    PipelineFailureText failure_;
    // 번호가 이 캐시의 것인지 견주는 값이다. 프로세스에서 하나뿐이다.
    uint64 identity_ = 0;
    UniquePtr<PipelineStateTable> states_;
    // 상태가 너무 많다고 알렸는가다.
    bool warnedStates_ = false;
};

} // namespace rocks::render
