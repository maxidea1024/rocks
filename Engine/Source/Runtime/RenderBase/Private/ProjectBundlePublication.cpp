#include <RenderBase/ProjectBundlePublication.h>

#include <string.h>

// 채택 Project 묶음 게시다(Docs/Design/MaterialSystem 11.6절 MDS-3 세부). 규칙은 공개 헤더 주석을
// 따른다.
namespace rocks::render {

const char* ProjectBundleSourceName(ProjectBundleSource source) noexcept {
    switch (source) {
    case ProjectBundleSource::None:
        return "None";
    case ProjectBundleSource::Cooked:
        return "Cooked";
    case ProjectBundleSource::Provider:
        return "Provider";
    }

    return "unknown";
}

ProjectBundlePublication::ProjectBundlePublication(Allocator& allocator) noexcept
    : bundles_(allocator) {
}

Result<void> ProjectBundlePublication::Publish(ProjectBundleSource source, StringView formatId,
                                               Span<const uint64> bundleIds) noexcept {
    if (source == ProjectBundleSource::None || formatId.ByteCount() >= sizeof(format_)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < bundleIds.Size(); ++index) {
        if (bundleIds[index] == 0 || (index > 0 && bundleIds[index - 1] >= bundleIds[index])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    platform::LockGuard lock(gate_);
    ++generation_;
    bundles_.Clear();
    if (!bundles_.TryAppend(bundleIds)) {
        source_ = ProjectBundleSource::None;
        format_[0] = '\0';
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    memcpy(format_, formatId.Data(), formatId.ByteCount());
    format_[formatId.ByteCount()] = '\0';
    source_ = source;
    return Result<void>::Success();
}

void ProjectBundlePublication::Clear() noexcept {
    platform::LockGuard lock(gate_);
    ++generation_;
    bundles_.Clear();
    format_[0] = '\0';
    source_ = ProjectBundleSource::None;
}

ProjectBundleSource ProjectBundlePublication::Source() const noexcept {
    platform::LockGuard lock(gate_);
    return source_;
}

void ProjectBundlePublication::CopyFormatId(
    char (&out)[shader::MaxShaderFormatIdBytes]) const noexcept {
    platform::LockGuard lock(gate_);
    memcpy(out, format_, sizeof(format_));
}

bool ProjectBundlePublication::Contains(uint64 bundleId) const noexcept {
    platform::LockGuard lock(gate_);
    // 목록은 오름차순이다(Publish 검사) — 이진 탐색.
    usize low = 0;
    usize high = bundles_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (bundles_[middle] < bundleId) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < bundles_.Size() && bundles_[low] == bundleId;
}

usize ProjectBundlePublication::BundleCount() const noexcept {
    platform::LockGuard lock(gate_);
    return bundles_.Size();
}

uint64 ProjectBundlePublication::Generation() const noexcept {
    platform::LockGuard lock(gate_);
    return generation_;
}

} // namespace rocks::render
