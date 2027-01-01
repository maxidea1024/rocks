#include <RenderBase/PipelineCache.h>
#include <RenderBase/PipelineCreationTimer.h>

#include <Core/Hash/TypeHash.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <string.h>

// 파이프라인 캐시(Docs/Design/RenderBase 9.7절)다. 규칙은 공개 헤더 주석을 따른다.
namespace rocks::render {

namespace pipeline_cache_detail {

// 키 byte를 쌓는다(구조체 padding을 담지 않도록 칸마다 쓴다).
class KeyWriter {
public:
    explicit KeyWriter(Array<uint8>& out) noexcept : out_(out) {
    }

    template <class T>
    void Put(const T& value) noexcept {
        Bytes(&value, sizeof(T));
    }

    void Text(StringView text) noexcept {
        Put(static_cast<uint32>(text.ByteCount()));
        Bytes(text.Data(), text.ByteCount());
    }

    void Bytes(const void* data, usize bytes) noexcept {
        if (bytes == 0) {
            return;
        }

        auto appended = out_.TryAppendUninitialized(bytes);
        if (!appended) {
            failed_ = true;
            return;
        }

        memcpy(appended.Value().Data(), data, bytes);
    }

    bool Failed() const noexcept {
        return failed_;
    }

private:
    Array<uint8>& out_;
    bool failed_ = false;
};

void PutStencil(KeyWriter& key, const graphics::StencilFace& face) noexcept {
    key.Put(face.compare);
    key.Put(face.fail);
    key.Put(face.depthFail);
    key.Put(face.pass);
}

void PutNames(KeyWriter& key, const graphics::PipelineBindingNames& names) noexcept {
    for (uint32 slot = 0; slot < graphics::MaxPipelineNamedSlots; ++slot) {
        key.Text(names.bufferViews[slot]);
        key.Text(names.writableBuffers[slot]);
        key.Text(names.writableTextures[slot]);
    }
}

// 키 종류 표지다(그래픽·compute 키가 섞이지 않게 맨 앞에 둔다).
constexpr uint8 GraphicsKeyKind = 0;
constexpr uint8 ComputeKeyKind = 1;

bool BuildKey(const GraphicsPipelineRequest& request, const ContentHash& vertexCode,
              const ContentHash& pixelCode, Array<uint8>& out) noexcept {
    out.Clear();
    KeyWriter key(out);
    const graphics::PipelineDesc& state = request.state;
    key.Put(GraphicsKeyKind);
    key.Bytes(vertexCode.bytes, sizeof(vertexCode.bytes));
    key.Bytes(pixelCode.bytes, sizeof(pixelCode.bytes));
    key.Put(static_cast<uint32>(state.layout.attributes.Size()));
    for (const graphics::VertexAttribute& attribute : state.layout.attributes) {
        key.Put(attribute.location);
        key.Put(attribute.format);
        key.Put(attribute.stream);
        key.Put(attribute.offset);
    }

    key.Put(static_cast<uint32>(state.layout.streams.Size()));
    for (const graphics::VertexStream& stream : state.layout.streams) {
        key.Put(stream.stride);
        key.Put(stream.stepRate);
    }

    key.Put(state.topology);
    key.Put(state.colorTargetCount);
    for (uint32 index = 0; index < state.colorTargetCount && index < graphics::MaxColorTargets;
         ++index) {
        const graphics::ColorTargetBlend& blend = state.blend[index];
        key.Put(state.colorFormats[index]);
        key.Put(blend.enable);
        key.Put(blend.sourceColor);
        key.Put(blend.destinationColor);
        key.Put(blend.colorOperation);
        key.Put(blend.sourceAlpha);
        key.Put(blend.destinationAlpha);
        key.Put(blend.alphaOperation);
        key.Put(blend.writeMask);
    }

    key.Put(state.alphaToCoverage);
    key.Put(state.depthFormat);
    const graphics::DepthStencilState& depth = state.depthStencil;
    key.Put(depth.depthTest);
    key.Put(depth.depthWrite);
    key.Put(depth.depthCompare);
    key.Put(depth.stencilTest);
    key.Put(depth.stencilReadMask);
    key.Put(depth.stencilWriteMask);
    PutStencil(key, depth.front);
    PutStencil(key, depth.back);
    key.Put(state.raster.cullMode);
    key.Put(state.raster.fillMode);
    key.Put(state.raster.depthBias);
    key.Put(state.raster.depthBiasSlope);
    key.Put(state.raster.depthBiasClamp);
    key.Put(state.raster.depthClamp);
    key.Put(state.drawConstantBytes);
    key.Put(state.sampleCount);
    PutNames(key, state.bindings);
    return !key.Failed();
}

bool BuildKey(const ComputePipelineRequest& request, const ContentHash& code,
              Array<uint8>& out) noexcept {
    out.Clear();
    KeyWriter key(out);
    key.Put(ComputeKeyKind);
    key.Bytes(code.bytes, sizeof(code.bytes));
    key.Put(request.state.drawConstantBytes);
    PutNames(key, request.state.bindings);
    return !key.Failed();
}

uint64 HashKey(Span<const uint8> key) noexcept {
    uint64 hash = MixHash(key.Size());
    usize index = 0;
    for (; index + sizeof(uint64) <= key.Size(); index += sizeof(uint64)) {
        uint64 word = 0;
        memcpy(&word, key.Data() + index, sizeof(word));
        hash = HashCombine(hash, word);
    }

    uint64 tail = 0;
    if (index < key.Size()) {
        memcpy(&tail, key.Data() + index, key.Size() - index);
        hash = HashCombine(hash, tail);
    }

    return hash;
}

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

// 두 집합이 요청을 받을 수 있는가다. 하나라도 회수되었으면 기다려도 되지 않으므로 Destroyed가
// 앞선다.
Result<void> CheckStates(const ShaderSet& set, const ShaderSet& pixelSet) noexcept {
    const ShaderSetState state = set.State();
    const ShaderSetState pixelState = &pixelSet != &set ? pixelSet.State() : state;
    if (state == ShaderSetState::Retired || pixelState == ShaderSetState::Retired) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    return state == ShaderSetState::Ready && pixelState == ShaderSetState::Ready
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::NotReady);
}

} // namespace pipeline_cache_detail

using namespace pipeline_cache_detail;

PipelineCache::PipelineCache(Allocator& allocator, graphics::Device& device) noexcept
    : allocator_(allocator), device_(device), entries_(allocator), index_(allocator) {
}

PipelineCache::~PipelineCache() noexcept {
    Clear();
}

bool PipelineCache::KeyView::operator==(const KeyView& other) const noexcept {
    return size == other.size && (size == 0 || memcmp(data, other.data, size) == 0);
}

PipelineCache::Entry* PipelineCache::FindLocked(const Key& key) const noexcept {
    Entry* const* found = index_.Find(KeyView(key));
    return found != nullptr ? *found : nullptr;
}

bool PipelineCache::IsUser(const Entry& entry, const User& user) noexcept {
    for (const User& known : entry.users) {
        if (known == user) {
            return true;
        }
    }

    return false;
}

Result<void> PipelineCache::AddUserLocked(Entry& entry, const User& user) noexcept {
    if (IsUser(entry, user)) {
        return Result<void>::Success();
    }

    return entry.users.TryPushBack(user) ? Result<void>::Success()
                                         : Result<void>::Failure(ErrorCode::OutOfMemory);
}

void PipelineCache::RemoveLocked(usize index) noexcept {
    // 표가 항목의 키 byte를 빌리므로 표에서 먼저 뺀다.
    (void)index_.Erase(KeyView(entries_[index]->key));
    (void)entries_.TryRemoveAtSwap(index);
}

template <class Check, class Create>
Result<graphics::PipelineHandle>
PipelineCache::FindOrMake(Key&& key, const Work& work, Check&& check, Create&& create) noexcept {
    using Outcome = Result<graphics::PipelineHandle>;
    key.hash = HashKey(key.bytes.View());
    const User user{work.set->Epoch(), work.pixelSet->Epoch()};
    platform::LockGuard lock(gate_);
    for (Entry* found = FindLocked(key); found != nullptr; found = FindLocked(key)) {
        if (found->state == EntryState::Compiling) {
            // 기다리는 동안 항목이 사라질 수 있으므로 깨면 처음부터 다시 찾는다.
            ++waits_;
            (void)finished_.Wait(gate_);
            continue;
        }

        if (auto ready = CheckStates(*work.set, *work.pixelSet); !ready) {
            // Retire한 집합은 전부터 쓰던 것만 쓸 수 있다. 여기서 쓰는 쪽으로 적으면, 이미 놓은
            // 집합의 몫이 되살아나 회수되지 않는다.
            if (!IsUser(*found, user)) {
                return Outcome::Failure(ready.Error());
            }
        } else if (auto added = AddUserLocked(*found, user); !added) {
            return Outcome::Failure(added.Error());
        }

        if (found->state == EntryState::Failed) {
            return Outcome::Failure(found->error);
        }

        ++hits_;
        return Outcome::Success(found->pipeline);
    }

    ++misses_;
    if (auto ready = CheckStates(*work.set, *work.pixelSet); !ready) {
        return Outcome::Failure(ready.Error());
    }

    if (auto checked = check(); !checked) {
        return Outcome::Failure(checked.Error());
    }

    // 만든 뒤에 담지 못하는 일이 없도록 자리를 먼저 마련한다.
    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_, Move(key));
    if (!made || !entries_.TryReserve(entries_.Size() + 1)) {
        return Outcome::Failure(ErrorCode::OutOfMemory);
    }

    Entry* entry = made.Value().Get();
    if (auto added = AddUserLocked(*entry, user); !added) {
        return Outcome::Failure(added.Error());
    }

    if (auto listed = index_.Insert(KeyView(entry->key), entry); !listed) {
        return Outcome::Failure(listed.Error());
    }

    (void)entries_.TryPushBack(Move(made.Value()));
    auto pipeline = Outcome::Failure(ErrorCode::Destroyed);
    {
        platform::UnlockGuard unlocked(gate_);
        // lease는 만드는 동안만 잡는다. 만든 파이프라인은 장치 셰이더를 붙잡지 않는다.
        if (work.set->TryAcquireLease()) {
            if (work.pixelSet->TryAcquireLease()) {
                pipeline = create();
                // 만드는 동안 집합이 회수되면 장치가 사라진 셰이더를 거절할 수 있다. 코드의 잘못이
                // 아니므로 실패로 기억하지 않는다.
                if (!pipeline && !CheckStates(*work.set, *work.pixelSet)) {
                    pipeline = Outcome::Failure(ErrorCode::Destroyed);
                }

                work.pixelSet->ReleaseLease();
            }

            work.set->ReleaseLease();
        }
    }

    finished_.NotifyAll();
    const bool discarded = entry->users.IsEmpty();
    if (pipeline && !discarded) {
        entry->state = EntryState::Ready;
        entry->pipeline = pipeline.Value();
        return pipeline;
    }

    if (!pipeline && !discarded && !MayRecover(pipeline.Error())) {
        entry->state = EntryState::Failed;
        entry->error = pipeline.Error();
        return pipeline;
    }

    if (pipeline) {
        // 만드는 동안 집합이 사라졌다. 장치의 회수는 소유 스레드만 하므로 여기서는 끝났다고만
        // 적고, 다음 ReplaceSet·RetireSet·Clear가 회수한다.
        entry->state = EntryState::Ready;
        entry->pipeline = pipeline.Value();
        return Outcome::Failure(ErrorCode::Destroyed);
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].Get() == entry) {
            RemoveLocked(index);
            break;
        }
    }

    return pipeline;
}

Result<graphics::PipelineHandle>
PipelineCache::FindOrCreate(const GraphicsPipelineRequest& request) noexcept {
    using Outcome = Result<graphics::PipelineHandle>;
    if (request.set == nullptr) {
        return Outcome::Failure(ErrorCode::InvalidArgument);
    }

    ShaderSet& set = *request.set;
    ShaderSet& pixelSet = request.pixelSet != nullptr ? *request.pixelSet : set;
    if (!HasEntries(set) || !HasEntries(pixelSet)) {
        return Outcome::Failure(CheckStates(set, pixelSet).Error());
    }

    const shader::ShaderLibraryEntry* vertexEntry = set.Entry(request.vertexEntry);
    const shader::ShaderLibraryEntry* pixelEntry = pixelSet.Entry(request.pixelEntry);
    if (vertexEntry == nullptr || pixelEntry == nullptr ||
        vertexEntry->stage != shader::ShaderStageVertex ||
        pixelEntry->stage != shader::ShaderStagePixel) {
        return Outcome::Failure(ErrorCode::InvalidArgument);
    }

    Key key(allocator_);
    key.code = set.Library().CodeHash(vertexEntry->codeIndex);
    key.pixelCode = pixelSet.Library().CodeHash(pixelEntry->codeIndex);
    if (!BuildKey(request, key.code, key.pixelCode, key.bytes)) {
        return Outcome::Failure(ErrorCode::OutOfMemory);
    }

    const auto check = [&]() noexcept -> Result<void> {
        // 연결 규칙은 형식 backend의 것이다(D3D 앞부분, Vulkan·GLES location — ShaderSystem
        // 7.2절 7항).
        const char* reason = "";
        const shader::ShaderStageLinkRule rule =
            shader::ShaderStageLinkRuleFor(set.Library().Facts().backend);
        if (!shader::CheckShaderStageLink(*set.BindingLayout(request.vertexEntry),
                                          *pixelSet.BindingLayout(request.pixelEntry), &reason,
                                          rule)) {
            linkFailure_ = reason;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<void>::Success();
    };
    return FindOrMake(Move(key), Work{&set, &pixelSet}, check, [&]() noexcept -> Outcome {
        PipelineCreationTimer timer;
        timer.Start(set, request.vertexEntry, &pixelSet, request.pixelEntry);
        auto vertex = set.DeviceShader(request.vertexEntry);
        if (!vertex) {
            return Outcome::Failure(vertex.Error());
        }

        auto pixel = pixelSet.DeviceShader(request.pixelEntry);
        if (!pixel) {
            return Outcome::Failure(pixel.Error());
        }

        graphics::PipelineDesc desc = request.state;
        desc.vertexShader = vertex.Value();
        desc.pixelShader = pixel.Value();
        auto made = device_.CreatePipeline(desc);
        timer.Finish(made.IsOk());
        return made;
    });
}

Result<graphics::PipelineHandle>
PipelineCache::FindOrCreate(const ComputePipelineRequest& request) noexcept {
    using Outcome = Result<graphics::PipelineHandle>;
    if (request.set == nullptr) {
        return Outcome::Failure(ErrorCode::InvalidArgument);
    }

    ShaderSet& set = *request.set;
    if (!HasEntries(set)) {
        return Outcome::Failure(CheckStates(set, set).Error());
    }

    const shader::ShaderLibraryEntry* computeEntry = set.Entry(request.computeEntry);
    if (computeEntry == nullptr || computeEntry->stage != shader::ShaderStageCompute) {
        return Outcome::Failure(ErrorCode::InvalidArgument);
    }

    Key key(allocator_);
    key.code = set.Library().CodeHash(computeEntry->codeIndex);
    key.pixelCode = key.code;
    if (!BuildKey(request, key.code, key.bytes)) {
        return Outcome::Failure(ErrorCode::OutOfMemory);
    }

    const auto check = []() noexcept { return Result<void>::Success(); };
    return FindOrMake(Move(key), Work{&set, &set}, check, [&]() noexcept -> Outcome {
        PipelineCreationTimer timer;
        timer.Start(set, request.computeEntry);
        auto compute = set.DeviceShader(request.computeEntry);
        if (!compute) {
            return Outcome::Failure(compute.Error());
        }

        graphics::ComputePipelineDesc desc = request.state;
        desc.computeShader = compute.Value();
        auto made = device_.CreateComputePipeline(desc);
        timer.Finish(made.IsOk());
        return made;
    });
}

void PipelineCache::DropUsers(const ShaderSet& previous, const ShaderSet* next) noexcept {
    platform::LockGuard lock(gate_);
    const uint64 epoch = previous.Epoch();
    for (usize index = entries_.Size(); index > 0; --index) {
        Entry& entry = *entries_[index - 1];
        for (usize at = entry.users.Size(); at > 0; --at) {
            User user = entry.users[at - 1];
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
            (void)AddUserLocked(entry, user);
        }

        if (!entry.users.IsEmpty() || entry.state == EntryState::Compiling) {
            continue;
        }

        if (entry.state == EntryState::Ready) {
            device_.Retire(entry.pipeline);
        }

        RemoveLocked(index - 1);
    }
}

void PipelineCache::ReplaceSet(const ShaderSet& previous, const ShaderSet& next) noexcept {
    DropUsers(previous, next.State() == ShaderSetState::Ready ? &next : nullptr);
}

void PipelineCache::RetireSet(const ShaderSet& set) noexcept {
    DropUsers(set, nullptr);
}

void PipelineCache::Clear() noexcept {
    platform::LockGuard lock(gate_);
    while (!entries_.IsEmpty()) {
        const usize last = entries_.Size() - 1;
        if (entries_[last]->state == EntryState::Compiling) {
            ++waits_;
            (void)finished_.Wait(gate_);
            continue;
        }

        if (entries_[last]->state == EntryState::Ready) {
            device_.Retire(entries_[last]->pipeline);
        }

        RemoveLocked(last);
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
    for (const UniquePtr<Entry>& entry : entries_) {
        count += entry->state == EntryState::Ready && !entry->users.IsEmpty() ? 1 : 0;
    }

    return count;
}

usize PipelineCache::FailedCount() const noexcept {
    platform::LockGuard lock(gate_);
    usize count = 0;
    for (const UniquePtr<Entry>& entry : entries_) {
        count += entry->state == EntryState::Failed ? 1 : 0;
    }

    return count;
}

const char* PipelineCache::LastLinkFailure() const noexcept {
    platform::LockGuard lock(gate_);
    return linkFailure_;
}

} // namespace rocks::render
