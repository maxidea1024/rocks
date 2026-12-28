// 텍스처 패치가 읽는 render target(Docs/Design/Terrain 17.10절).
#include "TerrainPatchTargets.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainTargetStore.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <GraphicsTypes/PixelFormat.h>
#include <WorldIntegration/Textures/RenderTargetPixels.h>
#include <WorldIntegration/Textures/RenderTargetSource.h>

namespace rocks {

namespace {

// 풀기를 바꾸면 올린다. 저장된 지형의 패치가 다시 병합된다.
constexpr uint32 PatchTargetDecodeVersion = 1;
constexpr usize PatchTargetPackedTexelBytes = 4;
constexpr float PatchTargetPackedHigh = 256.0f;

// 세 색이 같은 값인 형식이다. 회색 텍스처 에셋과 같은 규칙이다(15.5절).
bool PatchTargetIsGrey(graphics::PixelFormat format) noexcept {
    return format == graphics::PixelFormat::R8Unorm || format == graphics::PixelFormat::R16Float ||
           format == graphics::PixelFormat::R32Float;
}

float PatchTargetValue(const LinearColor& texel, bool isGrey,
                       TerrainPatchImageChannel channel) noexcept {
    float value = texel.r;
    if (channel == TerrainPatchImageChannel::Alpha) {
        // alpha가 없는 형식은 1로 풀려 있다.
        value = texel.a;
    } else if (!isGrey) {
        switch (channel) {
        case TerrainPatchImageChannel::Green:
            value = texel.g;
            break;
        case TerrainPatchImageChannel::Blue:
            value = texel.b;
            break;
        case TerrainPatchImageChannel::Luminance:
            value = texel.Luminance();
            break;
        default:
            break;
        }
    }

    return math::IsFinite(value) ? value : 0.0f;
}

// R과 G를 높이의 위와 아래 byte로 읽는다.
Result<void> PatchTargetReadPacked(const RenderTargetRead& read, Span<float> out) noexcept {
    if (read.format != graphics::PixelFormat::RGBA8Unorm) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const Span<const uint8> bytes = read.pixels.View();
    for (usize texel = 0; texel < out.Size(); ++texel) {
        const uint8* const from = bytes.Data() + texel * PatchTargetPackedTexelBytes;
        out[texel] =
            static_cast<float>(from[0]) * PatchTargetPackedHigh + static_cast<float>(from[1]);
    }

    return Result<void>::Success();
}

Result<void> PatchTargetReadChannel(const RenderTargetRead& read, TerrainPatchImageChannel channel,
                                    Span<float> out) noexcept {
    // 행 하나씩 푼다. 전체를 선형 색으로 풀면 값의 네 배를 더 쓴다.
    Array<LinearColor> row(TerrainAllocator());
    if (auto sized = row.TryResize(read.width); !sized) {
        return sized;
    }

    const bool isGrey = PatchTargetIsGrey(read.format);
    const Span<const uint8> bytes = read.pixels.View();
    for (uint32 y = 0; y < read.height; ++y) {
        auto decoded =
            RenderTargetToLinear(read.format, bytes.Slice(usize{y} * read.rowBytes, read.rowBytes),
                                 Span<LinearColor>(row.Data(), row.Size()));
        if (!decoded) {
            return decoded;
        }

        for (uint32 x = 0; x < read.width; ++x) {
            out[usize{y} * read.width + x] = PatchTargetValue(row[x], isGrey, channel);
        }
    }

    return Result<void>::Success();
}

template <class T>
void PatchTargetHashNumber(ContentHasher& hasher, T value) noexcept {
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value)));
}

TerrainPatchTargets::Description PatchTargetDescribe(const RenderTargetRead& read) noexcept {
    ContentHasher hasher;
    PatchTargetHashNumber(hasher, PatchTargetDecodeVersion);
    PatchTargetHashNumber(hasher, static_cast<uint32>(read.format));
    PatchTargetHashNumber(hasher, read.width);
    PatchTargetHashNumber(hasher, read.height);
    hasher.Update(read.pixels.View());
    return {.state = hasher.Finish(),
            .size = IntVec2(static_cast<int32>(read.width), static_cast<int32>(read.height))};
}

} // namespace

TerrainPatchTargets::~TerrainPatchTargets() {
    Clear();
}

TerrainPatchTargets::Entry* TerrainPatchTargets::Find(const AssetId& target) noexcept {
    for (Entry& entry : entries_) {
        if (entry.target == target) {
            return &entry;
        }
    }

    return nullptr;
}

Result<TerrainPatchTargets::Entry*> TerrainPatchTargets::Ask(const AssetId& target) noexcept {
    using Asked = Result<Entry*>;
    if (!store_.IsAttached()) {
        return Asked::Failure(ErrorCode::Unsupported);
    }

    if (Entry* const found = Find(target)) {
        found->isAsked = true;
        found->isKept = false;
        return Asked::Success(found);
    }

    Entry entry;
    entry.target = target;
    if (auto added = entries_.TryPushBack(Move(entry)); !added) {
        return Asked::Failure(added.Error());
    }

    return Asked::Success(&entries_[entries_.Size() - 1]);
}

Result<TerrainPatchTargets::Description>
TerrainPatchTargets::Describe(const AssetId& target) noexcept {
    using Described = Result<Description>;
    auto asked = Ask(target);
    if (!asked) {
        return Described::Failure(asked.Error());
    }

    const Entry& entry = *asked.Value();
    return entry.error == ErrorCode::None ? Described::Success(entry.description)
                                          : Described::Failure(entry.error);
}

Result<SharedPtr<const TerrainPatchImage>>
TerrainPatchTargets::Decode(const AssetId& target, TerrainPatchImageChannel channel) noexcept {
    using Decoded = Result<SharedPtr<const TerrainPatchImage>>;
    auto asked = Ask(target);
    if (!asked) {
        return Decoded::Failure(asked.Error());
    }

    const Entry& entry = *asked.Value();
    if (entry.error != ErrorCode::None) {
        return Decoded::Failure(entry.error);
    }

    TerrainPatchImage image;
    image.size = entry.description.size;
    if (auto sized = image.values.TryResize(usize{entry.image.width} * entry.image.height);
        !sized) {
        return Decoded::Failure(sized.Error());
    }

    const Span<float> values(image.values.Data(), image.values.Size());
    auto read = channel == TerrainPatchImageChannel::PackedHeight
                    ? PatchTargetReadPacked(entry.image, values)
                    : PatchTargetReadChannel(entry.image, channel, values);
    if (!read) {
        return Decoded::Failure(read.Error());
    }

    auto made = SharedPtr<TerrainPatchImage>::TryMake(TerrainAllocator(), Move(image));
    return made ? Decoded::Success(SharedPtr<const TerrainPatchImage>(Move(made.Value())))
                : Decoded::Failure(made.Error());
}

bool TerrainPatchTargets::IsPending(const AssetId& target) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.target == target) {
            return entry.error == ErrorCode::NotReady;
        }
    }

    return false;
}

void TerrainPatchTargets::BeginReview() noexcept {
    for (Entry& entry : entries_) {
        entry.isAsked = false;
    }
}

void TerrainPatchTargets::EndReview() noexcept {
    for (usize index = entries_.Size(); index > 0; --index) {
        Entry& entry = entries_[index - 1];
        if (entry.isAsked) {
            continue;
        }

        if (!HasContents(entry)) {
            Release(entry);
            (void)entries_.TryRemoveAtSwap(index - 1);
            continue;
        }

        if (!entry.isKept) {
            // 다시 물으면 GPU에서 읽는다.
            CancelRead(entry);
            (void)Fail(entry, ErrorCode::NotReady);
            entry.hasRead = false;
            entry.isKept = true;
        }
    }
}

bool TerrainPatchTargets::HasContents(const Entry& entry) const noexcept {
    if (!entry.isAcquired) {
        return false;
    }

    const auto target = store_.Describe(entry.target);
    // 텍스처를 다시 만드는 중이면 아직 모른다.
    return target ? target.Value().isWritten : target.Error() == ErrorCode::NotReady;
}

bool TerrainPatchTargets::Update() noexcept {
    if (!store_.IsReady()) {
        return false;
    }

    bool isChanged = false;
    for (Entry& entry : entries_) {
        isChanged = Advance(entry) || isChanged;
    }

    return isChanged;
}

bool TerrainPatchTargets::Advance(Entry& entry) noexcept {
    if (entry.isKept) {
        return false;
    }

    if (!entry.isAcquired) {
        if (entry.error != ErrorCode::NotReady) {
            // 에셋이 바뀔 때까지 되풀이하지 않는다.
            return false;
        }

        if (auto acquired = store_.Acquire(entry.target); !acquired) {
            return Fail(entry, acquired.Error());
        }

        entry.isAcquired = true;
    }

    bool isChanged = entry.read != 0 && Take(entry);
    auto target = store_.Describe(entry.target);
    if (!target) {
        // 텍스처를 만드는 중이면 쥔 내용을 그대로 쓴다.
        return (target.Error() != ErrorCode::NotReady && Fail(entry, target.Error())) || isChanged;
    }

    const RenderTargetWriteTarget& now = target.Value();
    if (!now.isWritten) {
        // 그린 적이 없거나, 모양을 바꿔 내용이 사라졌다.
        CancelRead(entry);
        entry.hasRead = false;
        return Fail(entry, ErrorCode::NotFound) || isChanged;
    }

    if (entry.read != 0 ||
        (entry.hasRead && entry.version == now.version && entry.revision == now.contentRevision)) {
        return isChanged;
    }

    entry.hasRead = true;
    entry.hasReadFailed = false;
    entry.version = now.version;
    entry.revision = now.contentRevision;
    auto number = store_.Read(entry.target);
    if (!number) {
        entry.hasReadFailed = true;
        return Fail(entry, number.Error()) || isChanged;
    }

    entry.read = number.Value();
    // 처음 그린 것을 읽는 동안에는 그린 적이 없다고 하지 않는다.
    return (entry.error != ErrorCode::None && Fail(entry, ErrorCode::NotReady)) || isChanged;
}

bool TerrainPatchTargets::Take(Entry& entry) noexcept {
    auto taken = store_.Take(entry.read);
    if (!taken) {
        if (taken.Error() == ErrorCode::NotReady) {
            return false;
        }

        // 다음에 그리거나 에셋이 바뀔 때 다시 읽는다.
        entry.read = 0;
        entry.hasReadFailed = true;
        return Fail(entry, taken.Error());
    }

    entry.read = 0;
    const Description description = PatchTargetDescribe(taken.Value());
    const bool isSame =
        entry.error == ErrorCode::None && entry.description.state == description.state;
    entry.image = Move(taken.Value());
    entry.description = description;
    entry.error = ErrorCode::None;
    return !isSame;
}

bool TerrainPatchTargets::Fail(Entry& entry, ErrorCode error) noexcept {
    const bool isChanged = entry.error != error;
    entry.error = error;
    entry.image = RenderTargetRead();
    return isChanged;
}

void TerrainPatchTargets::CancelRead(Entry& entry) noexcept {
    if (entry.read != 0) {
        store_.Cancel(entry.read);
        entry.read = 0;
    }
}

void TerrainPatchTargets::Release(Entry& entry) noexcept {
    CancelRead(entry);

    if (entry.isAcquired) {
        store_.Release(entry.target);
        entry.isAcquired = false;
    }
}

void TerrainPatchTargets::RetryFailed() noexcept {
    for (Entry& entry : entries_) {
        if (!entry.isAcquired || entry.hasReadFailed) {
            entry.error = ErrorCode::NotReady;
            entry.hasRead = false;
            entry.hasReadFailed = false;
        }
    }
}

bool TerrainPatchTargets::IsBusy() const noexcept {
    // 그릴 준비가 되지 않았으면 프레임을 이어도 오지 않는다.
    if (!store_.IsReady()) {
        return false;
    }

    for (const Entry& entry : entries_) {
        // NotReady는 텍스처나 결과를 기다리는 것이다.
        if (!entry.isKept && (entry.read != 0 || entry.error == ErrorCode::NotReady)) {
            return true;
        }
    }

    return false;
}

void TerrainPatchTargets::Clear() noexcept {
    for (Entry& entry : entries_) {
        Release(entry);
    }

    entries_.Clear();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
