#include <RenderBase/PipelineCache.h>

#include "PipelineCacheEntry.h"
#include "PipelineMake.h"
#include "PipelineStateTable.h"
#include "RemovedPipelines.h"

#include <Core/Diagnostics/Log.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <RenderBase/PipelineCompiler.h>
#include <RenderBase/PipelineCreationLog.h>
#include <ShaderCore/ShaderBindingLayout.h>

// 파이프라인 캐시(Docs/Design/RenderBase 9.7절)다. 규칙은 공개 헤더 주석을 따른다.
//
// 잠금을 쥔 채로는 표와 목록만 고친다. 드라이버, 로그, 장치의 회수는 잠금을 놓은 뒤에 한다. 그래서
// 그 일을 하는 객체(PipelineMakeResult, RemovedPipelines)를 늘 잠금보다 먼저 선언한다.
namespace rocks::render {

namespace pipeline_cache_detail {

constexpr LogCategory LogPipelineCache{"Pipeline"};
// 캐시 일련번호 발급기다(0은 쓰지 않는다).
uint64 nextIdentity = 0;

// 다시 해 보면 될 수 있는 실패라 기억하지 않는가다.
bool MayRecover(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::Destroyed ||
           error == ErrorCode::NotReady;
}

// 항목과 코드 해시를 읽을 수 있는가다. Retire한 집합도 사라질 때까지는 읽을 수 있다.
bool HasEntries(const ShaderSet& set) noexcept {
    const ShaderSetState state = set.State();
    return state == ShaderSetState::Ready || state == ShaderSetState::Retired;
}

PipelineCacheUser UserOf(const PipelineWork& work) noexcept {
    return PipelineCacheUser{work.Set().Epoch(), work.PixelSet().Epoch()};
}

bool IsUser(const PipelineCacheEntry& entry, const PipelineCacheUser& user) noexcept {
    for (const PipelineCacheUser& known : entry.users) {
        if (known == user) {
            return true;
        }
    }

    return false;
}

// user를 항목에 적는다(이미 있으면 그대로다).
Result<void> AddUser(PipelineCacheEntry& entry, const PipelineCacheUser& user) noexcept {
    if (IsUser(entry, user)) {
        return Result<void>::Success();
    }

    return entry.users.TryPushBack(user) ? Result<void>::Success()
                                         : Result<void>::Failure(ErrorCode::OutOfMemory);
}

// VS와 PS 사이의 연결을 본다. 규칙은 형식 backend의 것이다(D3D 앞부분, Vulkan·GLES location —
// ShaderSystem 7.2절 7항). compute는 볼 것이 없다. 틀리면 까닭을, 맞으면 빈 글을 돌려준다.
StringView LinkProblem(const PipelineWork& work) noexcept {
    if (work.IsCompute()) {
        return StringView();
    }

    const char* reason = "";
    const shader::ShaderStageLinkRule rule =
        shader::ShaderStageLinkRuleFor(work.Set().Library().Facts().backend);
    return shader::CheckShaderStageLink(*work.Set().BindingLayout(work.entry),
                                        *work.PixelSet().BindingLayout(work.pixelEntry), &reason,
                                        rule)
               ? StringView()
               : StringView(reason);
}

// 작업 스레드가 드라이버를 부르는 동안의 우선순위다(PipelineCompileContext).
struct DriverPriority {
    static void Lower(void* user) noexcept {
        const DriverPriority& self = *static_cast<const DriverPriority*>(user);
        if (!self.lowers) {
            return;
        }

        (void)platform::TrySetCurrentThreadPriority(platform::ThreadPriority::BelowNormal);
        // 기다리는 lane은 boosted를 먼저 적고 이 스레드를 올린다. 방금 내린 것이 그것을 덮었을 수
        // 있으므로 다시 본다.
        if (self.entry->boosted.Load<platform::MemoryOrder::SequentiallyConsistent>() != 0) {
            (void)platform::TrySetCurrentThreadPriority(platform::ThreadPriority::Normal);
        }
    }

    static void Restore(void* user) noexcept {
        if (static_cast<const DriverPriority*>(user)->lowers) {
            (void)platform::TrySetCurrentThreadPriority(platform::ThreadPriority::Normal);
        }
    }

    const PipelineCacheEntry* entry = nullptr;
    bool lowers = false;
};

} // namespace pipeline_cache_detail

using namespace pipeline_cache_detail;

PipelineCache::KeyView::KeyView(const PipelineCacheKey& source) noexcept
    : key(&source), hash(source.hash) {
}

bool PipelineCache::KeyView::operator==(const KeyView& other) const noexcept {
    return *key == *other.key;
}

PipelineCache::PipelineCache(Allocator& allocator, graphics::Device& device,
                             PipelineCompiler* compiler) noexcept
    : allocator_(allocator), device_(device), compiler_(compiler),
      gate_(compiler != nullptr ? compiler->gate_ : ownGate_), entries_(allocator),
      index_(allocator), serials_(allocator),
      identity_(platform::AtomicFetchAdd(&nextIdentity, uint64{1}) + 1) {
    if (compiler_ != nullptr) {
        platform::LockGuard lock(gate_);
        compiler_->AttachLocked(*this);
    }
}

PipelineCache::~PipelineCache() noexcept {
    Clear();
    if (compiler_ != nullptr) {
        platform::LockGuard lock(gate_);
        compiler_->DetachLocked(*this);
    }
}

ErrorCode PipelineCache::RefuseLocked(ErrorCode error, StringView reason) noexcept {
    failure_.Assign(reason.IsEmpty() ? StringView(ErrorCodeName(error)) : reason);
    return error;
}

PipelineCacheEntry* PipelineCache::FindLocked(const PipelineCacheKey& key) const noexcept {
    PipelineCacheEntry* const* found = index_.Find(KeyView(key));
    return found != nullptr ? *found : nullptr;
}

Result<void> PipelineCache::AddUserLocked(PipelineCacheEntry& entry,
                                          const PipelineCacheUser& user) noexcept {
    const bool abandoned = entry.users.IsEmpty();
    auto added = AddUser(entry, user);
    if (added && abandoned) {
        // 버렸던 것을 다시 쓴다. Readiness의 답이 Missing에서 바뀐다.
        ++changes_;
    }

    return added;
}

Result<PipelineCacheEntry*> PipelineCache::AddLocked(const PipelineCacheKey& key,
                                                     const PipelineCacheUser& user) noexcept {
    using Outcome = Result<PipelineCacheEntry*>;
    // 만든 뒤에 담지 못하는 일이 없도록 자리를 먼저 마련한다.
    auto made = UniquePtr<PipelineCacheEntry>::TryMake(allocator_, allocator_, key);
    if (!made || !entries_.TryEnsureCapacity(entries_.Size() + 1)) {
        return Outcome::Failure(ErrorCode::OutOfMemory);
    }

    PipelineCacheEntry* entry = made.Value().Get();
    entry->cache = this;
    entry->serial = lastSerial_ + 1;
    entry->index = entries_.Size();
    if (!AddUser(*entry, user) || !serials_.Insert(entry->serial, entry)) {
        return Outcome::Failure(ErrorCode::OutOfMemory);
    }

    if (!index_.Insert(KeyView(entry->key), entry)) {
        (void)serials_.Erase(entry->serial);
        return Outcome::Failure(ErrorCode::OutOfMemory);
    }

    ++lastSerial_;
    (void)entries_.TryPushBack(Move(made.Value()));
    return Outcome::Success(entry);
}

void PipelineCache::RemoveLocked(PipelineCacheEntry& entry, RemovedPipelines& removed) noexcept {
    if (compiler_ != nullptr) {
        if (entry.state == PipelineCacheState::Queued) {
            compiler_->UnlinkLocked(entry);
        }

        compiler_->MarkRequiredLocked(entry, false);
    }

    // 표가 항목의 키를 빌리므로 표에서 먼저 뺀다.
    (void)index_.Erase(KeyView(entry.key));
    (void)serials_.Erase(entry.serial);
    const usize index = entry.index;
    removed.Add(Move(entries_[index]));
    (void)entries_.TryRemoveAtSwap(index);
    if (index < entries_.Size()) {
        entries_[index]->index = index;
    }

    ++changes_;
}

// 조건 변수가 놓았다 다시 잡는 잠금이 gate_인 것을 분석은 모른다.
void PipelineCache::WaitLocked(PipelineCacheEntry& entry) noexcept ROCKS_NO_THREAD_SAFETY_ANALYSIS {
    entry.awaited = true;
    if (entry.worker != nullptr && entry.boosted.Load<platform::MemoryOrder::Relaxed>() == 0) {
        // 잠금 안이라 그 스레드는 아직 이 항목을 만드는 중이다.
        entry.boosted.Store<platform::MemoryOrder::SequentiallyConsistent>(1);
        (void)entry.worker->TrySetPriority(platform::ThreadPriority::Normal);
    }

    ++waits_;
    (void)finished_.Wait(gate_);
}

void PipelineCache::SettleLocked(PipelineCacheEntry& entry, const PipelineMakeResult& made,
                                 RemovedPipelines& removed) noexcept {
    finished_.NotifyAll();
    ++changes_;
    if (compiler_ != nullptr) {
        compiler_->MarkRequiredLocked(entry, false);
    }

    const bool discarded = entry.users.IsEmpty();
    if (made.pipeline) {
        // 쓰는 집합이 만드는 동안 사라졌더라도, 장치의 회수는 소유 스레드만 하므로 여기서는
        // 끝났다고만 적는다.
        entry.state = PipelineCacheState::Ready;
        entry.pipeline = made.pipeline.Value();
        abandoned_ = abandoned_ || discarded;
        return;
    }

    const ErrorCode error = made.pipeline.Error();
    if (discarded || MayRecover(error)) {
        RemoveLocked(entry, removed);
        return;
    }

    entry.state = PipelineCacheState::Failed;
    entry.error = error;
    if (auto text = UniquePtr<PipelineFailureText>::TryMake(allocator_, made.text)) {
        entry.failure = Move(text.Value());
    }
}

Result<graphics::PipelineHandle> PipelineCache::FindOrMake(const PipelineWork& work,
                                                           const PipelineCacheKey& key) noexcept {
    using Outcome = Result<graphics::PipelineHandle>;
    const PipelineCacheUser user = UserOf(work);
    PipelineCreationLog* const log = work.Set().PipelineLog();
    PipelineMakeResult made;
    // 작업 스레드가 만든 것을 기다렸을 때의 기록이다.
    PipelineMakeResult awaited;
    PipelineCreationLog* firstUse = nullptr;
    PipelineCacheEntry* entry = nullptr;
    uint64 waited = 0;
    bool late = false;
    const auto run = [&]() noexcept -> Outcome {
        RemovedPipelines removed(device_);
        platform::LockGuard lock(gate_);
        for (PipelineCacheEntry* found = FindLocked(key); found != nullptr;
             found = FindLocked(key)) {
            if (found->state == PipelineCacheState::Compiling) {
                // 기다리는 동안 항목이 사라질 수 있으므로 깨면 처음부터 다시 찾는다.
                const bool prewarming = found->worker != nullptr;
                const uint64 began =
                    prewarming && log != nullptr ? platform::MonotonicNanoseconds() : 0;
                WaitLocked(*found);
                late = late || prewarming;
                waited +=
                    prewarming && log != nullptr ? platform::MonotonicNanoseconds() - began : 0;
                continue;
            }

            if (late && found->late) {
                // 함께 기다린 lane 가운데 하나만 적는다. 작업 스레드가 적으면 이 프레임이 끝난
                // 뒤일 수 있다.
                awaited.log = found->late->log;
                awaited.record = found->late->record;
                awaited.record.cause = PipelineCreationCause::Late;
                awaited.record.blockedNanoseconds = waited;
                found->late.Reset();
            }

            auto ready = CheckPipelineSets(work.Set(), work.PixelSet());
            if (!ready) {
                // Retire한 집합은 전부터 쓰던 것만 쓸 수 있다. 여기서 쓰는 쪽으로 적으면, 이미
                // 놓은 집합의 몫이 되살아나 회수되지 않는다. 아직 만들지 않은 것은 만들 수 없다.
                if (found->state == PipelineCacheState::Queued || !IsUser(*found, user)) {
                    return Outcome::Failure(RefuseLocked(ready.Error(), StringView()));
                }
            } else if (auto added = AddUserLocked(*found, user); !added) {
                return Outcome::Failure(RefuseLocked(added.Error(), StringView()));
            }

            if (found->state == PipelineCacheState::Queued) {
                // 차례를 기다리지 않고 여기서 만든다.
                compiler_->UnlinkLocked(*found);
                found->queued.Reset();
                found->state = PipelineCacheState::Compiling;
                late = true;
                entry = found;
                break;
            }

            if (found->state == PipelineCacheState::Failed) {
                return Outcome::Failure(RefuseLocked(
                    found->error, found->failure ? found->failure->View() : StringView()));
            }

            if (found->unused) {
                found->unused = false;
                firstUse = log;
            }

            ++hits_;
            failure_.Assign(StringView());
            return Outcome::Success(found->pipeline);
        }

        ++misses_;
        if (entry == nullptr) {
            if (auto ready = CheckPipelineSets(work.Set(), work.PixelSet()); !ready) {
                return Outcome::Failure(RefuseLocked(ready.Error(), StringView()));
            }

            if (const StringView problem = LinkProblem(work); !problem.IsEmpty()) {
                return Outcome::Failure(RefuseLocked(ErrorCode::InvalidArgument, problem));
            }

            auto added = AddLocked(key, user);
            if (!added) {
                return Outcome::Failure(RefuseLocked(added.Error(), StringView()));
            }

            entry = added.Value();
        }

        {
            platform::UnlockGuard unlocked(gate_);
            // lease는 만드는 동안만 잡는다. 만든 파이프라인은 장치 셰이더를 붙잡지 않는다.
            if (work.Set().TryAcquireLease()) {
                if (work.PixelSet().TryAcquireLease()) {
                    graphics::PipelineCompileContext context;
                    MakePipeline(device_, work, context, made);
                    work.PixelSet().ReleaseLease();
                }

                work.Set().ReleaseLease();
            }
        }

        made.record.cause = late ? PipelineCreationCause::Late : PipelineCreationCause::Missed;
        made.record.blockedNanoseconds = made.record.driverNanoseconds + waited;
        const bool discarded = entry->users.IsEmpty();
        SettleLocked(*entry, made, removed);
        if (!made.pipeline) {
            return Outcome::Failure(RefuseLocked(made.pipeline.Error(), made.text.View()));
        }

        if (discarded) {
            return Outcome::Failure(RefuseLocked(ErrorCode::Destroyed, StringView()));
        }

        failure_.Assign(StringView());
        return Outcome::Success(made.pipeline.Value());
    };
    Outcome result = run();
    if (firstUse != nullptr) {
        firstUse->NoteFirstUse();
    }

    return result;
}

Result<PipelineTicket> PipelineCache::Enqueue(const PipelineWork& work, const PipelineCacheKey& key,
                                              PipelinePriority priority) noexcept {
    using Outcome = Result<PipelineTicket>;
    const PipelineCacheUser user = UserOf(work);
    platform::LockGuard lock(gate_);
    auto ready = CheckPipelineSets(work.Set(), work.PixelSet());
    if (PipelineCacheEntry* found = FindLocked(key); found != nullptr) {
        if (!ready) {
            if (!IsUser(*found, user)) {
                return Outcome::Failure(RefuseLocked(ready.Error(), StringView()));
            }
        } else if (auto added = AddUserLocked(*found, user); !added) {
            return Outcome::Failure(RefuseLocked(added.Error(), StringView()));
        }

        if (found->state == PipelineCacheState::Queued) {
            compiler_->RaiseLocked(*found, priority);
        } else if (found->state == PipelineCacheState::Compiling &&
                   priority == PipelinePriority::Required) {
            compiler_->MarkRequiredLocked(*found, true);
        }

        failure_.Assign(StringView());
        return Outcome::Success(PipelineTicket{found->serial});
    }

    if (!ready) {
        return Outcome::Failure(RefuseLocked(ready.Error(), StringView()));
    }

    // 준비를 마친 뒤에 닫혔을 수 있다.
    if (compiler_->closed_) {
        return Outcome::Failure(RefuseLocked(ErrorCode::Destroyed, StringView()));
    }

    if (const StringView problem = LinkProblem(work); !problem.IsEmpty()) {
        return Outcome::Failure(RefuseLocked(ErrorCode::InvalidArgument, problem));
    }

    auto queued = UniquePtr<QueuedPipeline>::TryMake(allocator_);
    if (!queued) {
        return Outcome::Failure(RefuseLocked(queued.Error(), StringView()));
    }

    if (auto assigned = queued.Value()->Assign(work); !assigned) {
        return Outcome::Failure(RefuseLocked(assigned.Error(), StringView()));
    }

    auto added = AddLocked(key, user);
    if (!added) {
        return Outcome::Failure(RefuseLocked(added.Error(), StringView()));
    }

    PipelineCacheEntry& entry = *added.Value();
    entry.queued = Move(queued.Value());
    entry.state = PipelineCacheState::Queued;
    compiler_->EnqueueLocked(entry, priority);
    failure_.Assign(StringView());
    return Outcome::Success(PipelineTicket{entry.serial});
}

// 컴파일러의 잠금이 gate_인 것을 분석은 모른다.
void PipelineCache::CompileQueued(
    PipelineCacheEntry& entry, platform::Thread& thread, bool lowersPriority,
    PipelineMakeResult& made, RemovedPipelines& removed) noexcept ROCKS_NO_THREAD_SAFETY_ANALYSIS {
    compiler_->UnlinkLocked(entry);
    entry.state = PipelineCacheState::Compiling;
    entry.worker = &thread;
    UniquePtr<QueuedPipeline> queued = Move(entry.queued);
    {
        platform::UnlockGuard unlocked(gate_);
        DriverPriority priority;
        priority.entry = &entry;
        priority.lowers = lowersPriority;
        graphics::PipelineCompileContext context;
        context.begin = &DriverPriority::Lower;
        context.end = &DriverPriority::Restore;
        context.user = &priority;
        MakePipeline(device_, queued->Work(), context, made);
        // 상태를 바꾸기 전에 놓는다. 나중에 놓으면 기다리던 Clear가 먼저 돌아가 집합을 없애려다
        // lease에 막힌다.
        queued->ReleaseSets();
    }

    entry.worker = nullptr;
    made.record.cause = PipelineCreationCause::Prewarm;
    made.reportsFailure = true;
    if (made.log != nullptr && entry.awaited) {
        // 기다린 lane이 적는다. 넘길 자리를 마련하지 못하면 미리 만든 것으로 남는다.
        if (auto late = UniquePtr<PipelineLateRecord>::TryMake(allocator_)) {
            late.Value()->record = made.record;
            late.Value()->log = made.log;
            entry.late = Move(late.Value());
            made.log = nullptr;
        }
    }

    entry.unused = made.pipeline.IsOk() && !entry.awaited;
    SettleLocked(entry, made, removed);
}

Result<void> PipelineCache::BuildWork(const PipelineShaders& shaders, PipelineWork& work,
                                      PipelineCacheKey& key) noexcept {
    const auto refuse = [this](ErrorCode error, StringView reason) noexcept {
        platform::LockGuard lock(gate_);
        return Result<void>::Failure(RefuseLocked(error, reason));
    };
    if (shaders.set == nullptr) {
        return refuse(ErrorCode::InvalidArgument, "the pipeline request has no shader set");
    }

    work.set = shaders.set;
    work.pixelSet = shaders.pixelSet != nullptr ? shaders.pixelSet : shaders.set;
    work.entry = shaders.vertexEntry;
    work.pixelEntry = shaders.pixelEntry;
    const ShaderSet& set = work.Set();
    const ShaderSet& pixelSet = work.PixelSet();
    if (!HasEntries(set) || !HasEntries(pixelSet)) {
        return refuse(CheckPipelineSets(set, pixelSet).Error(), StringView());
    }

    const shader::ShaderLibraryEntry* vertexEntry = set.Entry(shaders.vertexEntry);
    const shader::ShaderLibraryEntry* pixelEntry = pixelSet.Entry(shaders.pixelEntry);
    if (vertexEntry == nullptr || pixelEntry == nullptr ||
        vertexEntry->stage != shader::ShaderStageVertex ||
        pixelEntry->stage != shader::ShaderStagePixel) {
        return refuse(ErrorCode::InvalidArgument,
                      "the pipeline request needs a vertex and a pixel shader of its sets");
    }

    key.code = set.Library().CodeHash(vertexEntry->codeIndex);
    key.pixelCode = pixelSet.Library().CodeHash(pixelEntry->codeIndex);
    return Result<void>::Success();
}

void PipelineCache::UseState(const PipelineStateRecord& state, PipelineWork& work,
                             PipelineCacheKey& key) noexcept {
    work.state = &state;
    key.state = &state;
    key.UpdateHash();
}

Result<void> PipelineCache::BuildWork(const GraphicsPipelineRequest& request, PipelineWork& work,
                                      PipelineCacheKey& key) noexcept {
    const PipelineShaders shaders{request.set, request.vertexEntry, request.pixelEntry,
                                  request.pixelSet};
    if (auto built = BuildWork(shaders, work, key); !built) {
        return built;
    }

    const auto state = StoreState(request.state);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    UseState(*state.Value(), work, key);
    return Result<void>::Success();
}

Result<const PipelineStateRecord*>
PipelineCache::StoreState(const graphics::PipelineDesc& state) noexcept {
    using Outcome = Result<const PipelineStateRecord*>;
    // 내용을 늘어놓는 일은 잠금 밖에서 한다.
    PipelineStateKey key(allocator_);
    const bool built = BuildPipelineStateKey(state, key);
    bool many = false;
    const auto store = [&]() noexcept -> Outcome {
        platform::LockGuard lock(gate_);
        if (!built) {
            return Outcome::Failure(RefuseLocked(ErrorCode::OutOfMemory, StringView()));
        }

        if (!states_) {
            auto made = UniquePtr<PipelineStateTable>::TryMake(allocator_, allocator_);
            if (!made) {
                return Outcome::Failure(RefuseLocked(made.Error(), StringView()));
            }

            states_ = Move(made.Value());
        }

        auto found = states_->FindOrAdd(state, Move(key));
        if (!found) {
            return Outcome::Failure(RefuseLocked(found.Error(), StringView()));
        }

        many = !warnedStates_ && states_->Size() > ManyPipelineStates;
        warnedStates_ = warnedStates_ || many;
        return found;
    };
    Outcome result = store();
    if (many) {
        Log::Warning(LogPipelineCache,
                     "More than {Count} pipeline states are registered; a value that changes per "
                     "draw may be part of the state",
                     ManyPipelineStates);
    }

    return result;
}

Result<PipelineStateId> PipelineCache::AddState(const graphics::PipelineDesc& state) noexcept {
    const auto stored = StoreState(state);
    return stored ? Result<PipelineStateId>::Success(PipelineStateId(stored.Value(), identity_))
                  : Result<PipelineStateId>::Failure(stored.Error());
}

Result<void> PipelineCache::BuildWork(const ComputePipelineRequest& request, PipelineWork& work,
                                      PipelineCacheKey& key) noexcept {
    const auto refuse = [this](ErrorCode error, StringView reason) noexcept {
        platform::LockGuard lock(gate_);
        return Result<void>::Failure(RefuseLocked(error, reason));
    };
    if (request.set == nullptr) {
        return refuse(ErrorCode::InvalidArgument, "the pipeline request has no shader set");
    }

    work.set = request.set;
    work.pixelSet = request.set;
    work.entry = request.computeEntry;
    const ShaderSet& set = work.Set();
    if (!HasEntries(set)) {
        return refuse(CheckPipelineSets(set, set).Error(), StringView());
    }

    const shader::ShaderLibraryEntry* computeEntry = set.Entry(request.computeEntry);
    if (computeEntry == nullptr || computeEntry->stage != shader::ShaderStageCompute) {
        return refuse(ErrorCode::InvalidArgument,
                      "the pipeline request needs a compute shader of its set");
    }

    key.code = set.Library().CodeHash(computeEntry->codeIndex);
    key.pixelCode = key.code;
    key.UpdateHash();
    return Result<void>::Success();
}

Result<graphics::PipelineHandle>
PipelineCache::FindOrCreate(const GraphicsPipelineRequest& request) noexcept {
    PipelineWork work;
    PipelineCacheKey key;
    if (auto built = BuildWork(request, work, key); !built) {
        return Result<graphics::PipelineHandle>::Failure(built.Error());
    }

    return FindOrMake(work, key);
}

Result<graphics::PipelineHandle> PipelineCache::FindOrCreate(const PipelineShaders& shaders,
                                                             PipelineStateId state) noexcept {
    using Outcome = Result<graphics::PipelineHandle>;
    // 다른 캐시의 상태는 이미 사라졌을 수 있으므로 읽기 전에 거절한다.
    if (!state.IsValid() || state.cache_ != identity_) {
        platform::LockGuard lock(gate_);
        return Outcome::Failure(
            RefuseLocked(ErrorCode::InvalidArgument, "the pipeline state is not of this cache"));
    }

    PipelineWork work;
    PipelineCacheKey key;
    if (auto built = BuildWork(shaders, work, key); !built) {
        return Outcome::Failure(built.Error());
    }

    UseState(*state.record_, work, key);
    return FindOrMake(work, key);
}

Result<graphics::PipelineHandle>
PipelineCache::FindOrCreate(const ComputePipelineRequest& request) noexcept {
    PipelineWork work;
    PipelineCacheKey key;
    if (auto built = BuildWork(request, work, key); !built) {
        return Result<graphics::PipelineHandle>::Failure(built.Error());
    }

    return FindOrMake(work, key);
}

Result<void> PipelineCache::PrepareRequest() noexcept {
    return compiler_ != nullptr ? compiler_->Prepare()
                                : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<PipelineTicket> PipelineCache::Request(const GraphicsPipelineRequest& request,
                                              PipelinePriority priority) noexcept {
    PipelineWork work;
    PipelineCacheKey key;
    if (auto prepared = PrepareRequest(); !prepared) {
        return Result<PipelineTicket>::Failure(prepared.Error());
    }

    if (auto built = BuildWork(request, work, key); !built) {
        return Result<PipelineTicket>::Failure(built.Error());
    }

    return Enqueue(work, key, priority);
}

Result<PipelineTicket> PipelineCache::Request(const ComputePipelineRequest& request,
                                              PipelinePriority priority) noexcept {
    PipelineWork work;
    PipelineCacheKey key;
    if (auto prepared = PrepareRequest(); !prepared) {
        return Result<PipelineTicket>::Failure(prepared.Error());
    }

    if (auto built = BuildWork(request, work, key); !built) {
        return Result<PipelineTicket>::Failure(built.Error());
    }

    return Enqueue(work, key, priority);
}

PipelineReadiness PipelineCache::Readiness(PipelineTicket ticket) const noexcept {
    platform::LockGuard lock(gate_);
    PipelineCacheEntry* const* found = serials_.Find(ticket.serial);
    if (found == nullptr || (*found)->users.IsEmpty()) {
        return PipelineReadiness::Missing;
    }

    switch ((*found)->state) {
    case PipelineCacheState::Queued:
    case PipelineCacheState::Compiling:
        return PipelineReadiness::Pending;
    case PipelineCacheState::Ready:
        return PipelineReadiness::Ready;
    case PipelineCacheState::Failed:
        return PipelineReadiness::Failed;
    }

    return PipelineReadiness::Missing;
}

uint64 PipelineCache::Collect() noexcept {
    RemovedPipelines removed(device_);
    platform::LockGuard lock(gate_);
    if (abandoned_) {
        abandoned_ = false;
        for (usize index = entries_.Size(); index > 0; --index) {
            PipelineCacheEntry& entry = *entries_[index - 1];
            if (entry.users.IsEmpty() && entry.state != PipelineCacheState::Compiling) {
                RemoveLocked(entry, removed);
            }
        }
    }

    return changes_;
}

void PipelineCache::ForgetFailuresLocked(RemovedPipelines& removed) noexcept {
    for (usize index = entries_.Size(); index > 0; --index) {
        if (entries_[index - 1]->state == PipelineCacheState::Failed) {
            RemoveLocked(*entries_[index - 1], removed);
        }
    }
}

void PipelineCache::ForgetFailures() noexcept {
    RemovedPipelines removed(device_);
    platform::LockGuard lock(gate_);
    ForgetFailuresLocked(removed);
}

void PipelineCache::DropUsers(const ShaderSet& previous, ShaderSet* next) noexcept {
    RemovedPipelines removed(device_);
    platform::LockGuard lock(gate_);
    const uint64 epoch = previous.Epoch();
    bool moved = false;
    for (usize index = entries_.Size(); index > 0; --index) {
        PipelineCacheEntry& entry = *entries_[index - 1];
        // 기다리는 요청은 셰이더를 집합에서 얻으므로 새 집합의 것으로 바꿔 쥔다. 바꾸지 못하면 다른
        // 집합이 함께 청했더라도 만들 수 없다. 그쪽은 번호가 사라진 것을 보고 다시 청한다.
        if (entry.state == PipelineCacheState::Queued && entry.queued->Uses(epoch) &&
            (next == nullptr ||
             !entry.queued->ReplaceSet(previous, *next, entry.key.code, entry.key.pixelCode))) {
            RemoveLocked(entry, removed);
            continue;
        }

        moved = moved || (entry.state == PipelineCacheState::Queued && next != nullptr &&
                          entry.queued->Uses(next->Epoch()));
        const bool hadUsers = !entry.users.IsEmpty();
        for (usize at = entry.users.Size(); at > 0; --at) {
            PipelineCacheUser user = entry.users[at - 1];
            const bool uses = user.epoch == epoch;
            const bool pixelUses = user.pixelEpoch == epoch;
            if (!uses && !pixelUses) {
                continue;
            }

            (void)entry.users.TryRemoveAtSwap(at - 1);
            if (next == nullptr || (uses && !next->Library().ContainsCode(entry.key.code)) ||
                (pixelUses && !next->Library().ContainsCode(entry.key.pixelCode))) {
                continue;
            }

            user.epoch = uses ? next->Epoch() : user.epoch;
            user.pixelEpoch = pixelUses ? next->Epoch() : user.pixelEpoch;
            // 방금 하나를 뺐으므로 자리가 있다.
            (void)AddUser(entry, user);
        }

        if (!entry.users.IsEmpty()) {
            continue;
        }

        if (entry.state != PipelineCacheState::Compiling) {
            RemoveLocked(entry, removed);
        } else if (hadUsers) {
            // 만드는 중이라 지울 수 없다. 기다리던 쪽에는 지금부터 없는 것이다.
            ++changes_;
            if (compiler_ != nullptr) {
                compiler_->MarkRequiredLocked(entry, false);
            }
        }
    }

    if (moved) {
        // 작업 스레드는 회수된 집합의 요청을 건너뛰고 잠들었을 수 있다.
        compiler_->available_.NotifyAll();
    }
}

void PipelineCache::ReplaceSet(const ShaderSet& previous, ShaderSet& next) noexcept {
    DropUsers(previous, next.State() == ShaderSetState::Ready ? &next : nullptr);
}

void PipelineCache::RetireSet(const ShaderSet& set) noexcept {
    DropUsers(set, nullptr);
}

void PipelineCache::Clear() noexcept {
    RemovedPipelines removed(device_);
    platform::LockGuard lock(gate_);
    while (!entries_.IsEmpty()) {
        // 기다리는 요청을 먼저 모두 지워, 만드는 중인 것만 남긴다.
        for (usize index = entries_.Size(); index > 0; --index) {
            if (entries_[index - 1]->state != PipelineCacheState::Compiling) {
                RemoveLocked(*entries_[index - 1], removed);
            }
        }

        if (!entries_.IsEmpty()) {
            WaitLocked(*entries_[entries_.Size() - 1]);
        }
    }
}

uint64 PipelineCache::Hits() const noexcept {
    platform::LockGuard lock(gate_);
    return hits_;
}

uint64 PipelineCache::Misses() const noexcept {
    platform::LockGuard lock(gate_);
    return misses_;
}

uint64 PipelineCache::Waits() const noexcept {
    platform::LockGuard lock(gate_);
    return waits_;
}

usize PipelineCache::Size() const noexcept {
    platform::LockGuard lock(gate_);
    usize count = 0;
    for (const UniquePtr<PipelineCacheEntry>& entry : entries_) {
        count += entry->state == PipelineCacheState::Ready && !entry->users.IsEmpty() ? 1 : 0;
    }

    return count;
}

usize PipelineCache::StateCount() const noexcept {
    platform::LockGuard lock(gate_);
    return states_ ? states_->Size() : 0;
}

usize PipelineCache::FailedCount() const noexcept {
    platform::LockGuard lock(gate_);
    usize count = 0;
    for (const UniquePtr<PipelineCacheEntry>& entry : entries_) {
        count += entry->state == PipelineCacheState::Failed ? 1 : 0;
    }

    return count;
}

PipelineFailureText PipelineCache::LastFailure() const noexcept {
    platform::LockGuard lock(gate_);
    return failure_;
}

} // namespace rocks::render
