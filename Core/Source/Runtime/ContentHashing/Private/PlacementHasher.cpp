#include <ContentHashing/PlacementHasher.h>

#include <Base/Endian.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

// 형식을 바꾸면 끝 번호를 올린다.
constexpr char PlacementDomain[] = "Rocks.Placements.1";

} // namespace

PlacementHasher::PlacementHasher(const ContentHash& base) noexcept {
    hasher_.Update(Span<const uint8>(reinterpret_cast<const uint8*>(PlacementDomain),
                                     sizeof(PlacementDomain)));
    hasher_.Update(Span<const uint8>(base.bytes, ContentHash::Bytes));
}

void PlacementHasher::Add(const Vec3d& position, const Quatd& rotation,
                          const Vec3d& scale) noexcept {
    const double reals[Reals] = {position.x, position.y, position.z, rotation.x, rotation.y,
                                 rotation.z, rotation.w, scale.x,    scale.y,    scale.z};
    for (const double real : reals) {
        StoreLittleEndian<uint64>(pending_ + pendingBytes_,
                                  platform::BitCast<uint64>(real == 0.0 ? 0.0 : real));
        pendingBytes_ += sizeof(double);
    }

    ++count_;
    if (pendingBytes_ == sizeof(pending_)) {
        Flush();
    }
}

ContentHash PlacementHasher::Finish() noexcept {
    Flush();
    uint8 count[sizeof(uint64)];
    StoreLittleEndian<uint64>(count, count_);
    hasher_.Update(Span<const uint8>(count, sizeof(count)));
    return hasher_.Finish();
}

void PlacementHasher::Flush() noexcept {
    hasher_.Update(Span<const uint8>(pending_, pendingBytes_));
    pendingBytes_ = 0;
}

} // namespace rocks
