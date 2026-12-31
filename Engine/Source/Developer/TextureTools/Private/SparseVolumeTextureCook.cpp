#include <TextureTools/SparseVolumeTextureCook.h>

#include <AssetCooker/CookBulkSource.h>
#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTextureFrame.h>
#include <TextureTools/SparseVolumeTextureBuild.h>
#include <TextureTools/SparseVolumeTextureSourceData.h>

// sparse volume texture 쿠킹 처리기다(Docs/Design/Renderer 48.11절 7).
namespace rocks {

namespace {

// 프레임이 만드는 bulk 둘이다. 번호는 너겟의 값 id이기도 하다.
enum SvtCookPart : usize {
    SvtResidentPart,
    SvtStreamablePart,
    SvtPartCount
};

struct SvtCookFrame {
    explicit SvtCookFrame(Allocator& allocator) noexcept
        : bytes{Array<uint8>(allocator), Array<uint8>(allocator)} {
    }

    SparseVolumeTextureSourceFrame source;
    SparseVolumeTextureHeader header;
    // 너겟 키다(캐시가 없으면 쓰지 않는다).
    ContentHash key{};
    // 빈 bulk의 ref는 비어 있다.
    BulkDataRef refs[SvtPartCount];
    // kept가 거짓이면 상한 때문에 놓은 것이다(쓸 때 다시 얻는다).
    Array<uint8> bytes[SvtPartCount];
    bool kept[SvtPartCount] = {};
};

bool SvtSameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || platform::MemoryCompare(left.Data(), right.Data(), left.Size()) == 0);
}

// 쿠킹 한 번이다. 패키지 writer에게는 만든 bulk를 앞에 둔 bulk 원본이다.
class SvtCook final : public PackageBulkSource {
public:
    SvtCook(CookContext& context, uint64 residentBytes, uint64& builds,
            ContentHash& lastKey) noexcept
        : context_(context), allocator_(*context.allocator), residentLimit_(residentBytes),
          builds_(builds), lastKey_(lastKey), frames_(allocator_), cooked_(allocator_),
          held_(allocator_) {
    }

    // 에셋을 읽고 프레임을 모두 만든다.
    Result<void> Prepare() noexcept;
    // 에셋의 쿠킹 칸과 만든 값을 맞바꾼다(두 번 부르면 처음으로 돌아온다).
    Result<void> Exchange() noexcept;

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override;
    Result<Span<const uint8>> ReadTransientBulk(const BulkDataRef& ref,
                                                Array<uint8>& scratch) noexcept override;
    Result<PackageStoredBulk> ReadStoredBulk(const BulkDataRef& ref) noexcept override;
    PackageBulkPlacement Placement(const BulkDataRef& ref) const noexcept override;

private:
    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail = 0) noexcept;
    // 할당·IO 실패가 아닌 원본 문제면 InvalidSource, 아니면 진단 없이 error다.
    Result<void> FailSource(usize frame, ErrorCode error) noexcept;
    Result<void> ReadAsset() noexcept;
    Result<void> CookFrame(usize index) noexcept;
    Result<void> MakeKey(SvtCookFrame& frame) noexcept;
    // 너겟에서 프레임의 두 bulk를 읽는다. 쓸 수 없는 적중은 치우고 거짓이다.
    Result<bool> FetchFrame(const SvtCookFrame& frame, Array<uint8> (&out)[SvtPartCount]) noexcept;
    // 쥘 bulk는 사본을, 놓을 bulk는 byte 자체를 너겟에 넣는다.
    Result<void> StoreFrame(const SvtCookFrame& frame,
                            Array<uint8> (&bytes)[SvtPartCount]) noexcept;
    // index 프레임의 bulk들을 상한 안에서 쥘지 정한다. 상주 bulk가 먼저다: 모자라면 뒤 프레임의
    // streamable부터 놓는다(writer가 상주 bulk를 모두 읽고 streamable을 읽으므로 둘 다 놓은
    // 프레임은 두 번 다시 만들어야 한다).
    void Reserve(usize index) noexcept;
    // 원본을 읽어 프레임의 두 bulk를 만든다.
    Result<void> BuildFrame(usize index, Array<uint8> (&out)[SvtPartCount]) noexcept;
    // 놓은 프레임의 bulk 하나를 다시 얻는다.
    Result<void> Recover(usize index, usize part, Array<uint8>& out) noexcept;
    // ref가 이 쿠킹이 만든 bulk면 그 프레임과 자리를 준다.
    bool Find(const BulkDataRef& ref, usize& index, usize& part) const noexcept;

    CookContext& context_;
    Allocator& allocator_;
    uint64 residentLimit_;
    uint64& builds_;
    ContentHash& lastKey_;
    ObjectHandle asset_{};
    // 에셋의 형식·fallback이다(AABB는 프레임마다 채운다).
    SparseVolumeTextureCreateInfo info_;
    SparseVolumeTextureAddressing addressing_;
    int32 mipCount_ = 0;
    Array<SvtCookFrame> frames_;
    // 쥐고 있는 byte 수(bulk 종류마다)와, streamable을 쥔 프레임이 있을 수 있는 범위의 끝이다.
    uint64 keptBytes_[SvtPartCount] = {};
    usize keptStreamableEnd_ = 0;
    // 에셋과 맞바꾸는 값이다.
    Array<SparseVolumeTextureFrame> cooked_;
    IntVec3 exchangedResolution_;
    int32 exchangedMipCount_ = 0;
    // ReadBulk가 놓은 프레임을 다시 얻어 두는 자리다(다음 호출까지).
    Array<uint8> held_;
};

Result<void> SvtCook::Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept {
    if (context_.failure != nullptr) {
        *context_.failure = AssetDiagnostic{};
        context_.failure->code = code;
        context_.failure->error = error;
        context_.failure->asset = context_.entry != nullptr ? context_.entry->id : AssetId{};
        context_.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

Result<void> SvtCook::FailSource(usize frame, ErrorCode error) noexcept {
    const bool isSource = error == ErrorCode::InvalidArgument || error == ErrorCode::CorruptData ||
                          error == ErrorCode::NotFound || error == ErrorCode::CapacityExceeded;
    return Fail(isSource ? AssetDiagnosticCode::InvalidSource : AssetDiagnosticCode::None, error,
                frame);
}

Result<void> SvtCook::ReadAsset() noexcept {
    auto found = context_.registry->FindChild(context_.access, context_.package, "");
    if (!found) {
        return Fail(AssetDiagnosticCode::None, found.Error());
    }

    asset_ = found.Value();
    auto borrowed = context_.registry->Resolve<SparseVolumeTexture>(context_.access, asset_);
    if (!borrowed) {
        return Fail(AssetDiagnosticCode::None, borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Fail(AssetDiagnosticCode::None, value.Error());
    }

    const SparseVolumeTexture& texture = *value.Value();
    addressing_.addressX = texture.addressX;
    addressing_.addressY = texture.addressY;
    addressing_.addressZ = texture.addressZ;
    for (const TextureAddress address : {texture.addressX, texture.addressY, texture.addressZ}) {
        if (address == TextureAddress::Border) {
            return Fail(AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument);
        }
    }

    SparseVolumeTextureHeader formats;
    formats.formatA = texture.formatA;
    formats.formatB = texture.formatB;
    info_.formatA = SparseVolumeAttributeFormat(formats, 0);
    info_.formatB = SparseVolumeAttributeFormat(formats, 1);
    // 모르는 번호는 Unknown이 되어 속성이 조용히 사라지므로 여기서 거부한다.
    if ((texture.formatA != 0 && info_.formatA == graphics::PixelFormat::Unknown) ||
        (texture.formatB != 0 && info_.formatB == graphics::PixelFormat::Unknown)) {
        return Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument);
    }

    info_.fallbackA = texture.fallbackA;
    info_.fallbackB = texture.fallbackB;
    const SparseVolumeTextureSourceSize size =
        DescribeSparseVolumeTextureSource(texture.sourceFrames.View());
    addressing_.volumeResolution = size.volumeResolution;
    mipCount_ = size.mipCount;
    exchangedResolution_ = size.volumeResolution;
    exchangedMipCount_ = size.mipCount;
    if (texture.sourceFrames.IsEmpty()) {
        return Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument);
    }

    if (auto reserved = frames_.TryReserve(texture.sourceFrames.Size()); !reserved) {
        return Fail(AssetDiagnosticCode::None, reserved.Error());
    }

    for (const SparseVolumeTextureSourceFrame& source : texture.sourceFrames) {
        auto frame = frames_.TryEmplaceBack(allocator_);
        if (!frame) {
            return Fail(AssetDiagnosticCode::None, frame.Error());
        }

        frame.Value()->source = source;
    }

    return Result<void>::Success();
}

Result<void> SvtCook::Prepare() noexcept {
    if (auto read = ReadAsset(); !read) {
        return read;
    }

    // 렌더링하지 않는 전용 서버는 크기와 변환만 쓴다(StaticMeshCook과 같은 판정).
    const bool renders = !context_.profile->graphicsBackends.IsEmpty();
    if (auto reserved = cooked_.TryReserve(frames_.Size()); !reserved) {
        return Fail(AssetDiagnosticCode::None, reserved.Error());
    }

    for (usize index = 0; index < frames_.Size(); ++index) {
        SvtCookFrame& frame = frames_[index];
        frame.header =
            MakeSparseVolumeTextureHeader(frame.source.aabbMin, frame.source.aabbMax, info_.formatA,
                                          info_.formatB, info_.fallbackA, info_.fallbackB);
        auto valid = AlignSparseVolumeTextureHeader(frame.header, mipCount_);
        valid = valid ? ValidateSparseVolumeTextureHeader(frame.header) : Move(valid);
        if (!valid || frame.source.bulk.IsEmpty()) {
            return FailSource(index, ErrorCode::InvalidArgument);
        }

        if (renders) {
            if (auto cooked = CookFrame(index); !cooked) {
                return cooked;
            }
        }

        SparseVolumeTextureFrame cooked;
        cooked.header = frame.header;
        cooked.transform = frame.source.transform;
        cooked.resident = frame.refs[SvtResidentPart];
        cooked.streamableMips = frame.refs[SvtStreamablePart];
        if (auto pushed = cooked_.TryPushBack(cooked); !pushed) {
            return Fail(AssetDiagnosticCode::None, pushed.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> SvtCook::CookFrame(usize index) noexcept {
    SvtCookFrame& frame = frames_[index];
    Array<uint8> bytes[SvtPartCount] = {Array<uint8>(allocator_), Array<uint8>(allocator_)};
    bool hit = false;
    if (context_.nuggets != nullptr) {
        if (auto made = MakeKey(frame); !made) {
            return made;
        }

        auto fetched = FetchFrame(frame, bytes);
        if (!fetched) {
            return Result<void>::Failure(fetched.Error());
        }

        hit = fetched.Value();
    }

    if (!hit || context_.verifyNuggets) {
        Array<uint8> built[SvtPartCount] = {Array<uint8>(allocator_), Array<uint8>(allocator_)};
        if (auto done = BuildFrame(index, built); !done) {
            return done;
        }

        for (usize part = 0; part < SvtPartCount; ++part) {
            if (hit && !SvtSameBytes(built[part], bytes[part])) {
                return Fail(AssetDiagnosticCode::NuggetMismatch, ErrorCode::InvalidArgument, index);
            }

            bytes[part] = Move(built[part]);
        }
    }

    for (usize part = 0; part < SvtPartCount; ++part) {
        if (!bytes[part].IsEmpty()) {
            frame.refs[part].bulkId =
                CookBulkIdFirst - static_cast<uint32>(index * SvtPartCount + part);
            frame.refs[part].rawBytes = bytes[part].Size();
            frame.refs[part].hash = ContentHasher::Hash(bytes[part].View());
        }
    }

    Reserve(index);
    if (context_.nuggets != nullptr && !hit) {
        if (auto stored = StoreFrame(frame, bytes); !stored) {
            return stored;
        }
    }

    for (usize part = 0; part < SvtPartCount; ++part) {
        if (frame.kept[part]) {
            frame.bytes[part] = Move(bytes[part]);
        }
    }

    return Result<void>::Success();
}

void SvtCook::Reserve(usize index) noexcept {
    SvtCookFrame& frame = frames_[index];
    uint64& residents = keptBytes_[SvtResidentPart];
    uint64& streamables = keptBytes_[SvtStreamablePart];
    const uint64 resident = frame.refs[SvtResidentPart].rawBytes;
    if (resident <= residentLimit_ - residents) {
        while (resident > residentLimit_ - residents - streamables) {
            SvtCookFrame& last = frames_[--keptStreamableEnd_];
            if (last.kept[SvtStreamablePart]) {
                last.kept[SvtStreamablePart] = false;
                last.bytes[SvtStreamablePart].Reset();
                streamables -= last.refs[SvtStreamablePart].rawBytes;
            }
        }

        frame.kept[SvtResidentPart] = true;
        residents += resident;
    }

    const uint64 streamable = frame.refs[SvtStreamablePart].rawBytes;
    if (streamable <= residentLimit_ - residents - streamables) {
        frame.kept[SvtStreamablePart] = true;
        streamables += streamable;
        keptStreamableEnd_ = index + 1;
    }
}

Result<void> SvtCook::MakeKey(SvtCookFrame& frame) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, SparseVolumeTextureNuggetProcessorId,
                         context_.nuggets->ProjectGeneration());
    writer.WriteU32(SparseVolumeTextureResidentVersion);
    writer.WriteU64(frame.source.bulk.rawBytes);
    writer.WriteDigest(frame.source.bulk.hash);
    for (const IntVec3& corner :
         {frame.source.aabbMin, frame.source.aabbMax, addressing_.volumeResolution}) {
        writer.WriteI64(corner.x);
        writer.WriteI64(corner.y);
        writer.WriteI64(corner.z);
    }

    writer.WriteU32(graphics::PixelFormatNumber(info_.formatA));
    writer.WriteU32(graphics::PixelFormatNumber(info_.formatB));
    for (const Vec4& fallback : {info_.fallbackA, info_.fallbackB}) {
        writer.WriteF32(fallback.x);
        writer.WriteF32(fallback.y);
        writer.WriteF32(fallback.z);
        writer.WriteF32(fallback.w);
    }

    writer.WriteI64(mipCount_);
    for (const TextureAddress address :
         {addressing_.addressX, addressing_.addressY, addressing_.addressZ}) {
        writer.WriteU32(static_cast<uint32>(address));
    }

    auto key = writer.Finish();
    if (!key) {
        return Fail(AssetDiagnosticCode::None, key.Error());
    }

    frame.key = key.Value();
    lastKey_ = frame.key;
    return Result<void>::Success();
}

Result<bool> SvtCook::FetchFrame(const SvtCookFrame& frame,
                                 Array<uint8> (&out)[SvtPartCount]) noexcept {
    NuggetCache& nuggets = *context_.nuggets;
    NuggetCacheGetResult got = nuggets.Get(NuggetCacheGet{NuggetBucketTexture, frame.key});
    if (got.failed && nuggets.IsRequired()) {
        return Result<bool>::Failure(Fail(AssetDiagnosticCode::None, got.error != ErrorCode::None
                                                                         ? got.error
                                                                         : ErrorCode::IoError)
                                         .Error());
    }

    if (got.status != NuggetStatus::Hit) {
        return Result<bool>::Success(false);
    }

    bool usable = got.values.Size() == SvtPartCount && got.values[0].id == SvtResidentPart &&
                  got.values[1].id == SvtStreamablePart;
    if (usable) {
        SparseVolumeTextureFrameData data(allocator_);
        auto decoded = DecodeSparseVolumeTextureFrame(frame.header, got.values[0].bytes.View(),
                                                      got.values[1].bytes.Size(), data);
        if (!decoded && decoded.Error() != ErrorCode::CorruptData) {
            return Result<bool>::Failure(Fail(AssetDiagnosticCode::None, decoded.Error()).Error());
        }

        // 빈 프레임처럼 작은 프레임은 mip이 에셋보다 적다.
        usable = decoded && data.mipCount <= mipCount_;
    }

    if (!usable) {
        // 치우지 않으면 다시 만든 값의 Put이 Conflict다.
        (void)nuggets.Reject(NuggetBucketTexture, frame.key, got.digest);
        return Result<bool>::Success(false);
    }

    for (usize part = 0; part < SvtPartCount; ++part) {
        out[part] = Move(got.values[part].bytes);
    }

    return Result<bool>::Success(true);
}

Result<void> SvtCook::StoreFrame(const SvtCookFrame& frame,
                                 Array<uint8> (&bytes)[SvtPartCount]) noexcept {
    // Put이 byte를 가져갈 수 있으므로 계속 쓸 것은 사본을 준다.
    NuggetValue values[SvtPartCount] = {NuggetValue(allocator_), NuggetValue(allocator_)};
    for (usize part = 0; part < SvtPartCount; ++part) {
        values[part].id = static_cast<uint32>(part);
        if (!frame.kept[part]) {
            values[part].bytes = Move(bytes[part]);
        } else if (auto copied = values[part].bytes.TryAppend(bytes[part].View()); !copied) {
            return Fail(AssetDiagnosticCode::None, copied.Error());
        }
    }

    NuggetCache& nuggets = *context_.nuggets;
    const NuggetCachePutResult stored = nuggets.Put(
        NuggetCachePut{NuggetBucketTexture, frame.key, Span<NuggetValue>(values, SvtPartCount)});
    if (stored.status == NuggetStatus::Conflict && context_.warnings != nullptr) {
        CookDiagnostic warning;
        warning.warning = true;
        warning.code = AssetDiagnosticCode::NuggetConflict;
        warning.asset = context_.entry != nullptr ? context_.entry->id : AssetId{};
        if (auto pushed = context_.warnings->TryPushBack(warning); !pushed) {
            return Fail(AssetDiagnosticCode::None, pushed.Error());
        }
    }

    if (stored.failed && nuggets.IsRequired()) {
        return Fail(AssetDiagnosticCode::None,
                    stored.error != ErrorCode::None ? stored.error : ErrorCode::IoError);
    }

    return Result<void>::Success();
}

Result<void> SvtCook::BuildFrame(usize index, Array<uint8> (&out)[SvtPartCount]) noexcept {
    const SvtCookFrame& frame = frames_[index];
    if (context_.bulkSource == nullptr) {
        return Fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument, index);
    }

    ++builds_;
    SparseVolumeTextureSource source(allocator_);
    {
        // 원본 byte는 풀고 나면 놓는다.
        Array<uint8> scratch(allocator_);
        auto bytes = context_.bulkSource->ReadTransientBulk(frame.source.bulk, scratch);
        if (!bytes) {
            return FailSource(index, bytes.Error());
        }

        SparseVolumeTextureCreateInfo info = info_;
        info.aabbMin = frame.source.aabbMin;
        info.aabbMax = frame.source.aabbMax;
        if (auto decoded = DecodeSparseVolumeTextureSource(info, bytes.Value(), source); !decoded) {
            return FailSource(index, decoded.Error());
        }
    }

    SparseVolumeTextureFrameData data(allocator_);
    auto done =
        BuildSparseVolumeTextureFrame(source, addressing_, mipCount_, data, out[SvtStreamablePart]);
    // 임포터가 만든 원본은 볼륨 최소가 0이라 넘지 않는다. 넘으면 런타임이 거부할 프레임이다.
    if (done && data.mipCount > mipCount_) {
        return FailSource(index, ErrorCode::InvalidArgument);
    }

    done = done ? EncodeSparseVolumeTextureFrame(data, out[SvtResidentPart]) : Move(done);
    return done ? Move(done) : FailSource(index, done.Error());
}

Result<void> SvtCook::Recover(usize index, usize part, Array<uint8>& out) noexcept {
    const SvtCookFrame& frame = frames_[index];
    const BulkDataRef& ref = frame.refs[part];
    if (context_.nuggets != nullptr) {
        const uint32 ids[1] = {static_cast<uint32>(part)};
        NuggetCacheGetResult got =
            context_.nuggets->Get(NuggetCacheGet{NuggetBucketTexture, frame.key, ids});
        if (got.status == NuggetStatus::Hit && got.values.Size() == 1 &&
            got.values[0].bytes.Size() == ref.rawBytes &&
            ContentHasher::Hash(got.values[0].bytes.View()) == ref.hash) {
            out = Move(got.values[0].bytes);
            return Result<void>::Success();
        }
    }

    Array<uint8> built[SvtPartCount] = {Array<uint8>(allocator_), Array<uint8>(allocator_)};
    if (auto done = BuildFrame(index, built); !done) {
        return done;
    }

    out = Move(built[part]);
    return Result<void>::Success();
}

bool SvtCook::Find(const BulkDataRef& ref, usize& index, usize& part) const noexcept {
    const usize slot = CookBulkIdFirst - ref.bulkId;
    index = slot / SvtPartCount;
    part = slot % SvtPartCount;
    return ref.bulkId != 0 && index < frames_.Size();
}

Result<Span<const uint8>> SvtCook::ReadBulk(const BulkDataRef& ref) noexcept {
    usize index = 0;
    usize part = 0;
    if (Find(ref, index, part)) {
        return ReadTransientBulk(ref, held_);
    }

    return context_.bulkSource != nullptr ? context_.bulkSource->ReadBulk(ref)
                                          : Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
}

Result<Span<const uint8>> SvtCook::ReadTransientBulk(const BulkDataRef& ref,
                                                     Array<uint8>& scratch) noexcept {
    usize index = 0;
    usize part = 0;
    if (!Find(ref, index, part)) {
        return context_.bulkSource != nullptr
                   ? context_.bulkSource->ReadTransientBulk(ref, scratch)
                   : Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    const SvtCookFrame& frame = frames_[index];
    if (frame.kept[part]) {
        return Result<Span<const uint8>>::Success(frame.bytes[part].View());
    }

    if (auto recovered = Recover(index, part, scratch); !recovered) {
        return Result<Span<const uint8>>::Failure(recovered.Error());
    }

    return Result<Span<const uint8>>::Success(scratch.View());
}

Result<PackageStoredBulk> SvtCook::ReadStoredBulk(const BulkDataRef& ref) noexcept {
    usize index = 0;
    usize part = 0;
    return Find(ref, index, part) || context_.bulkSource == nullptr
               ? Result<PackageStoredBulk>::Failure(ErrorCode::NotFound)
               : context_.bulkSource->ReadStoredBulk(ref);
}

PackageBulkPlacement SvtCook::Placement(const BulkDataRef& ref) const noexcept {
    usize index = 0;
    usize part = 0;
    if (Find(ref, index, part)) {
        return part == SvtStreamablePart ? PackageBulkPlacement::Sidecar
                                         : PackageBulkPlacement::Package;
    }

    return context_.bulkSource != nullptr ? context_.bulkSource->Placement(ref)
                                          : PackageBulkPlacement::Package;
}

Result<void> SvtCook::Exchange() noexcept {
    auto borrowed =
        context_.registry->ResolveForWrite<SparseVolumeTexture>(context_.access, asset_);
    if (!borrowed) {
        return Fail(AssetDiagnosticCode::None, borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Fail(AssetDiagnosticCode::None, value.Error());
    }

    SparseVolumeTexture& texture = *value.Value();
    Array<SparseVolumeTextureFrame> frames = Move(texture.frames);
    texture.frames = Move(cooked_);
    cooked_ = Move(frames);
    const IntVec3 resolution = texture.volumeResolution;
    texture.volumeResolution = exchangedResolution_;
    exchangedResolution_ = resolution;
    const int32 mipCount = texture.mipCount;
    texture.mipCount = exchangedMipCount_;
    exchangedMipCount_ = mipCount;
    return Result<void>::Success();
}

} // namespace

Result<void> SparseVolumeTextureCookProcessor::Cook(CookContext& context) const noexcept {
    SvtCook cook(context, residentBytes_, builds_, lastKey_);
    if (auto prepared = cook.Prepare(); !prepared) {
        return prepared;
    }

    if (auto placed = cook.Exchange(); !placed) {
        return placed;
    }

    CookContext write = context;
    write.bulkSource = &cook;
    Result<void> written = WriteCookedPackage(write, SparseVolumeStreamingBulkAlignment);
    Result<void> restored = cook.Exchange();
    return written ? Move(restored) : Move(written);
}

Result<void> RegisterSparseVolumeTextureCookProcessor(void* state,
                                                      CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<SparseVolumeTexture>(),
                          *static_cast<const SparseVolumeTextureCookProcessor*>(state));
}

} // namespace rocks
