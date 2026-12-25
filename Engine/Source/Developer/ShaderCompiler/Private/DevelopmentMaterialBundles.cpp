#include <ShaderCompiler/DevelopmentMaterialBundles.h>

#include <Core/Move.h>
#include <Platform/Clock.h>
#include <ShaderCore/ShaderLibrary.h>

// 개발 실행의 머티리얼 셰이더 묶음 표(Docs/Design/MaterialSystem 11.6절 "MDS-1 세부")다. 규칙은
// 공개 헤더 주석을 따른다.
namespace rocks::shader {

namespace {

// 나노초 → 밀리초다.
constexpr uint64 BundleTableNanosecondsPerMillisecond = 1'000'000;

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

Result<uint64> DevelopmentMaterialBundleTable::Publish(
    SharedPtr<const DevelopmentMaterialBundleSnapshot> snapshot) noexcept {
    if (!snapshot) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    uint64 generation = 0;
    {
        platform::LockGuard lock(gate_);
        snapshot_ = Move(snapshot);
        generation = ++generation_;
    }

    changed_.NotifyAll();
    return Result<uint64>::Success(generation);
}

DevelopmentMaterialBundleCurrent DevelopmentMaterialBundleTable::Current() const noexcept {
    platform::LockGuard lock(gate_);
    DevelopmentMaterialBundleCurrent current;
    current.snapshot = snapshot_;
    current.generation = generation_;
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

Result<uint64> DevelopmentMaterialBundleTable::PublishFailures(
    SharedPtr<const DevelopmentMaterialFailures> failures, uint64 generation) noexcept {
    if (!failures) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    // 앞 목록은 잠금 밖에서 놓는다.
    SharedPtr<const DevelopmentMaterialFailures> released;
    platform::LockGuard lock(gate_);
    released = Move(failures_);
    failures_ = Move(failures);
    failuresGeneration_ = generation;
    return Result<uint64>::Success(++failuresRevision_);
}

DevelopmentMaterialFailuresCurrent DevelopmentMaterialBundleTable::Failures() const noexcept {
    platform::LockGuard lock(gate_);
    return {
        .failures = failures_, .revision = failuresRevision_, .generation = failuresGeneration_};
}

uint64 DevelopmentMaterialBundleTable::FailuresRevision() const noexcept {
    platform::LockGuard lock(gate_);
    return failuresRevision_;
}

void DevelopmentMaterialBundleTable::ResetFailures() noexcept {
    SharedPtr<const DevelopmentMaterialFailures> released;
    platform::LockGuard lock(gate_);
    released = Move(failures_);
    failures_ = nullptr;
    failuresGeneration_ = 0;
    ++failuresRevision_;
}

void DevelopmentMaterialBundleTable::Reset() noexcept {
    SharedPtr<const DevelopmentMaterialBundleSnapshot> released;
    {
        platform::LockGuard lock(gate_);
        released = Move(snapshot_);
        snapshot_ = nullptr;
    }
}

DevelopmentMaterialBundleTable& DevelopmentMaterialBundles() noexcept {
    // 모듈 시작 hook보다 먼저 쓰일 수 있어 함수 안 정적 객체로 둔다.
    static DevelopmentMaterialBundleTable table;
    return table;
}

} // namespace rocks::shader
