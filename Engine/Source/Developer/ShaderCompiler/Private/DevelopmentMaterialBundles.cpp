#include <ShaderCompiler/DevelopmentMaterialBundles.h>

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Platform/Clock.h>
#include <ShaderCore/ShaderLibrary.h>

// 개발 실행의 머티리얼 셰이더 묶음 표(Docs/Design/MaterialSystem 11.6절 "MDS-1 세부")다. 규칙은
// 공개 헤더 주석을 따른다.
namespace rocks::shader {

namespace {

// 나노초 → 밀리초다.
constexpr uint64 BundleTableNanosecondsPerMillisecond = 1'000'000;

using BundleSnapshot = SharedPtr<const DevelopmentMaterialBundleSnapshot>;

// 두 칸을 이은 snapshot이다. 한쪽이 비었으면 다른 쪽 그대로라 할당하지 않는다. 새 목록은
// allocator에 만든다.
Result<BundleSnapshot> JoinBundleSnapshots(const BundleSnapshot& materials,
                                           const BundleSnapshot& previews,
                                           Allocator& allocator) noexcept {
    if (!previews || previews->Bundles().IsEmpty()) {
        return Result<BundleSnapshot>::Success(materials ? materials : previews);
    }

    if (!materials || materials->Bundles().IsEmpty()) {
        return Result<BundleSnapshot>::Success(previews);
    }

    auto joined = SharedPtr<DevelopmentMaterialBundleSnapshot>::TryMake(allocator, allocator);
    if (!joined) {
        return Result<BundleSnapshot>::Failure(joined.Error());
    }

    for (const BundleSnapshot* part : {&materials, &previews}) {
        if (auto added = joined.Value()->AddAll(**part); !added) {
            return Result<BundleSnapshot>::Failure(added.Error());
        }
    }

    return Result<BundleSnapshot>::Success(BundleSnapshot(Move(joined.Value())));
}

} // namespace

MaterialShaderBundle DevelopmentMaterialBundle::View() const noexcept {
    MaterialShaderBundle bundle;
    bundle.formatId = formatId.View();
    bundle.shaderSetId = shaderSetId;
    bundle.materialSource = source.View();
    bundle.traits = traits.View();
    bundle.vertexInputTypes = vertexInputTypes.View();
    bundle.asset = asset;
    return bundle;
}

Result<SharedPtr<const DevelopmentMaterialBundle>>
MakeDevelopmentMaterialBundle(Allocator& allocator, const MaterialShaderBundle& bundle) noexcept {
    using Made = Result<SharedPtr<const DevelopmentMaterialBundle>>;
    if (bundle.formatId.IsEmpty() || bundle.materialSource.IsEmpty()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<DevelopmentMaterialBundle>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    DevelopmentMaterialBundle& copy = *made.Value();
    copy.shaderSetId = bundle.shaderSetId;
    copy.asset = bundle.asset;
    if (!copy.formatId.TryAssign(bundle.formatId) ||
        !copy.source.TryAssign(bundle.materialSource) || !copy.traits.TryAppend(bundle.traits) ||
        !copy.vertexInputTypes.TryAppend(bundle.vertexInputTypes)) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    return Made::Success(SharedPtr<const DevelopmentMaterialBundle>(Move(made.Value())));
}

Result<void> DevelopmentMaterialBundleSnapshot::Add(const MaterialShaderBundle& bundle) noexcept {
    auto made = MakeDevelopmentMaterialBundle(bundles_.GetAllocator(), bundle);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    return AddShared(Move(made.Value()));
}

Result<void> DevelopmentMaterialBundleSnapshot::AddShared(
    SharedPtr<const DevelopmentMaterialBundle> bundle) noexcept {
    if (!bundle) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return bundles_.TryPushBack(Move(bundle));
}

Result<void>
DevelopmentMaterialBundleSnapshot::AddAll(const DevelopmentMaterialBundleSnapshot& other) noexcept {
    return bundles_.TryAppend(other.Bundles());
}

Result<void>
DevelopmentMaterialBundleSnapshot::Views(StringView formatId,
                                         Array<MaterialShaderBundle>& out) const noexcept {
    out.Clear();
    for (const SharedPtr<const DevelopmentMaterialBundle>& bundle : bundles_) {
        if (bundle->formatId.View() != formatId) {
            continue;
        }

        if (auto pushed = out.TryPushBack(bundle->View()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool DevelopmentMaterialBundleSnapshot::Contains(StringView formatId,
                                                 uint64 bundleId) const noexcept {
    for (const SharedPtr<const DevelopmentMaterialBundle>& bundle : bundles_) {
        if (bundle->formatId.View() == formatId &&
            MaterialShaderBundleId(bundle->shaderSetId) == bundleId) {
            return true;
        }
    }

    return false;
}

bool DevelopmentMaterialBundleCurrent::IsJudged(StringView formatId, uint64 bundleId,
                                                uint64 builtGeneration) const noexcept {
    for (usize index = 0; index < DevelopmentMaterialChannelCount; ++index) {
        if (channelGenerations[index] <= builtGeneration && channels[index] &&
            channels[index]->Contains(formatId, bundleId)) {
            return true;
        }
    }

    return false;
}

Result<uint64>
DevelopmentMaterialBundleTable::Publish(SharedPtr<const DevelopmentMaterialBundleSnapshot> snapshot,
                                        DevelopmentMaterialChannel channel) noexcept {
    if (!snapshot) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    constexpr usize Materials = static_cast<usize>(DevelopmentMaterialChannel::Materials);
    constexpr usize NodePreviews = static_cast<usize>(DevelopmentMaterialChannel::NodePreviews);
    const usize index = static_cast<usize>(channel);
    // 앞 값은 잠금 밖에서 놓는다.
    BundleSnapshot released;
    BundleSnapshot releasedChannel;
    uint64 generation = 0;
    {
        platform::LockGuard lock(gate_);
        auto joined = JoinBundleSnapshots(
            index == Materials ? snapshot : channels_[Materials],
            index == NodePreviews ? snapshot : channels_[NodePreviews], snapshot->GetAllocator());
        if (!joined) {
            return Result<uint64>::Failure(joined.Error());
        }

        released = Move(snapshot_);
        snapshot_ = Move(joined.Value());
        releasedChannel = Move(channels_[index]);
        channels_[index] = Move(snapshot);
        generation = ++generation_;
        channelGenerations_[index] = generation;
    }

    changed_.NotifyAll();
    return Result<uint64>::Success(generation);
}

DevelopmentMaterialBundleCurrent DevelopmentMaterialBundleTable::Current() const noexcept {
    platform::LockGuard lock(gate_);
    DevelopmentMaterialBundleCurrent current;
    current.snapshot = snapshot_;
    current.generation = generation_;
    for (usize index = 0; index < DevelopmentMaterialChannelCount; ++index) {
        current.channelGenerations[index] = channelGenerations_[index];
        current.channels[index] = channels_[index];
    }

    return current;
}

uint64 DevelopmentMaterialBundleTable::Generation() const noexcept {
    platform::LockGuard lock(gate_);
    return generation_;
}

bool DevelopmentMaterialBundleTable::WaitForChange(uint64 afterGeneration,
                                                   uint32 timeoutMilliseconds) const noexcept {
    const uint64 deadline =
        platform::MonotonicNanoseconds() +
        static_cast<uint64>(timeoutMilliseconds) * BundleTableNanosecondsPerMillisecond;
    platform::LockGuard lock(gate_);
    while (generation_ <= afterGeneration) {
        const uint64 now = platform::MonotonicNanoseconds();
        if (now >= deadline) {
            return false;
        }

        const uint64 remaining = (deadline - now + BundleTableNanosecondsPerMillisecond - 1) /
                                 BundleTableNanosecondsPerMillisecond;
        (void)changed_.Wait(gate_, static_cast<uint32>(remaining));
    }

    return true;
}

Result<uint64>
DevelopmentMaterialBundleTable::PublishResults(SharedPtr<const DevelopmentMaterialResults> results,
                                               uint64 generation) noexcept {
    if (!results) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    // 앞 결과는 잠금 밖에서 놓는다.
    SharedPtr<const DevelopmentMaterialResults> released;
    platform::LockGuard lock(gate_);
    released = Move(results_);
    results_ = Move(results);
    resultsGeneration_ = generation;
    finishedGeneration_ = generation > finishedGeneration_ ? generation : finishedGeneration_;
    return Result<uint64>::Success(++resultsRevision_);
}

void DevelopmentMaterialBundleTable::NoteStopped(uint64 generation) noexcept {
    platform::LockGuard lock(gate_);
    finishedGeneration_ = generation > finishedGeneration_ ? generation : finishedGeneration_;
}

DevelopmentMaterialResultsCurrent DevelopmentMaterialBundleTable::Results() const noexcept {
    platform::LockGuard lock(gate_);
    return {.results = results_,
            .revision = resultsRevision_,
            .generation = resultsGeneration_,
            .finishedGeneration = finishedGeneration_};
}

uint64 DevelopmentMaterialBundleTable::ResultsRevision() const noexcept {
    platform::LockGuard lock(gate_);
    return resultsRevision_;
}

void DevelopmentMaterialBundleTable::ResetResults() noexcept {
    SharedPtr<const DevelopmentMaterialResults> released;
    platform::LockGuard lock(gate_);
    released = Move(results_);
    results_ = nullptr;
    resultsGeneration_ = 0;
    finishedGeneration_ = 0;
    ++resultsRevision_;
}

void DevelopmentMaterialBundleTable::Reset(DevelopmentMaterialChannel channel) noexcept {
    constexpr usize Materials = static_cast<usize>(DevelopmentMaterialChannel::Materials);
    constexpr usize NodePreviews = static_cast<usize>(DevelopmentMaterialChannel::NodePreviews);
    BundleSnapshot released;
    BundleSnapshot releasedChannel;
    {
        platform::LockGuard lock(gate_);
        const usize index = static_cast<usize>(channel);
        released = Move(snapshot_);
        releasedChannel = Move(channels_[index]);
        channels_[index] = nullptr;
        // 이은 목록은 이 칸의 allocator에 있을 수 있어 남은 칸의 snapshot을 그대로 쓴다.
        snapshot_ = channels_[index == Materials ? NodePreviews : Materials];
    }
}

DevelopmentMaterialBundleTable& DevelopmentMaterialBundles() noexcept {
    // 모듈 시작 hook보다 먼저 쓰일 수 있어 함수 안 정적 객체로 둔다.
    static DevelopmentMaterialBundleTable table;
    return table;
}

} // namespace rocks::shader
