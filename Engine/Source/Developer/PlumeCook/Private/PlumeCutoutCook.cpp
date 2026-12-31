#include <Base/Compiler.h>

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetNugget/NuggetRecord.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <PlumeCook/PlumeCutoutBake.h>
#include <PlumeCook/PlumeEmitterCook.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <Texture/TextureSource.h>
#include "PlumeCutoutCook.h"

// 패키지 cutout 쿠킹이다(Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md 10.13.4절).
namespace rocks {

namespace {

Result<void> CutoutCookFail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                            AssetId related = AssetId{}) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->related = related;
    }

    return Result<void>::Failure(error);
}

#if ROCKS_WITH_EDITOR_DATA

// 너겟 값 id다: 정점 byte 한 칸, 굽기 경고(u32 unsupportedFormat·degenerateFrames) 한 칸 —
// 적중해도 처리기 경고가 같게 나오도록 함께 둔다.
constexpr uint32 CutoutValueId = 0;
constexpr uint32 CutoutWarningsValueId = 1;
constexpr usize CutoutWarningsBytes = 2 * sizeof(uint32);
// 프레임당 정점 수다.
constexpr usize CutoutFourVertexCount = 4;
constexpr usize CutoutEightVertexCount = 8;

Result<void> CutoutCookWarn(const CookContext& context, AssetDiagnosticCode code, AssetId related,
                            uint32 setting) noexcept {
    if (context.warnings == nullptr) {
        return Result<void>::Success();
    }

    CookDiagnostic warning;
    warning.warning = true;
    warning.code = code;
    warning.asset = context.entry != nullptr ? context.entry->id : AssetId{};
    warning.related = related;
    warning.setting = setting;
    return context.warnings->TryPushBack(warning);
}

// SubUV 수 한 축이다(10.13.1절 — 비유한·int32 범위 밖은 거짓, 1보다 작으면 1: UE
// PostEditChangeProperty가 축마다 1 이상으로 묶는다).
bool CutoutFramesOf(double value, int32& frames) noexcept {
    if (!math::IsFinite(value) || !math::TryTruncToInt32(value, frames)) {
        return false;
    }

    frames = math::Max(frames, 1);
    return true;
}

// 텍스처 패키지의 bulk 저장소다(같은 패키지면 대상 저장소, 아니면 열린 의존 — 없으면 연다).
// 같은 패키지 판정은 바깥 끝 handle로 한다(Build 의존 hook·정적 메시 쿠킹과 같다).
Result<PackageBulkSource*> CutoutTextureBulk(CookContext& context, bool samePackage,
                                             AssetId texturePackage) noexcept {
    if (samePackage) {
        return context.bulkSource != nullptr
                   ? Result<PackageBulkSource*>::Success(context.bulkSource)
                   : Result<PackageBulkSource*>::Failure(ErrorCode::NotFound);
    }

    if (texturePackage.IsNull() || context.dependencies == nullptr) {
        return Result<PackageBulkSource*>::Failure(ErrorCode::NotFound);
    }

    PackageBulkSource* source = context.dependencies->BulkSource(texturePackage);
    if (source == nullptr) {
        AssetDiagnostic failure;
        auto opened = context.dependencies->Open(texturePackage, &failure);
        if (!opened) {
            return Result<PackageBulkSource*>::Failure(opened.Error());
        }

        source = context.dependencies->BulkSource(texturePackage);
    }

    return source != nullptr ? Result<PackageBulkSource*>::Success(source)
                             : Result<PackageBulkSource*>::Failure(ErrorCode::NotFound);
}

// 굽기 입력의 너겟 키다(UE GetDDCKeyString 성분 — 원본 정체성·크기·SubUV·정점 수·문턱·소스
// 모드).
Result<ContentHash> CutoutNuggetKey(const NuggetCache& nuggets, const TextureSource& source,
                                    const PlumeCutoutCookJob& job, int32 bakeX,
                                    int32 bakeY) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, PlumeEmitterCookProcessorId, nuggets.ProjectGeneration());
    writer.WriteU32(PlumeCutoutBakeVersion);
    writer.WriteU64(source.bulk.rawBytes);
    writer.WriteDigest(source.bulk.hash);
    writer.WriteU32(static_cast<uint32>(source.format));
    writer.WriteU32(source.sizeX);
    writer.WriteU32(source.sizeY);
    writer.WriteU32(static_cast<uint32>(bakeX));
    writer.WriteU32(static_cast<uint32>(bakeY));
    writer.WriteU32(static_cast<uint32>(job.vertexCount));
    writer.WriteF32(job.alphaThreshold);
    writer.WriteU32(static_cast<uint32>(job.opacitySource));
    return writer.Finish();
}

Span<const uint8> CutoutBytes(const Array<Vec2>& vertices) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(vertices.Data()),
                             vertices.Size() * sizeof(Vec2));
}

bool CutoutSameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || platform::MemoryCompare(left.Data(), right.Data(), left.Size()) == 0);
}

// 굽기 결과의 경고 칸 byte다.
void CutoutWarningsOf(const PlumeCutoutBakeResult& result,
                      uint8 (&out)[CutoutWarningsBytes]) noexcept {
    const uint32 fields[2] = {result.unsupportedFormat ? 1u : 0u,
                              static_cast<uint32>(result.degenerateFrames)};
    platform::MemoryCopy(out, fields, sizeof(fields));
}

// 경고 칸 byte를 굽기 결과로 옮긴다(크기가 다르거나 값이 범위 밖이면 거짓 — 손상 원소).
bool CutoutReadWarnings(Span<const uint8> bytes, PlumeCutoutBakeResult& out) noexcept {
    if (bytes.Size() != CutoutWarningsBytes) {
        return false;
    }

    uint32 fields[2] = {};
    platform::MemoryCopy(fields, bytes.Data(), sizeof(fields));
    if (fields[0] > 1u || fields[1] > static_cast<uint32>(PlumeCutoutMaxFrames)) {
        return false;
    }

    out.unsupportedFormat = fields[0] != 0u;
    out.degenerateFrames = static_cast<int32>(fields[1]);
    return true;
}

// 너겟 byte를 정점으로 옮긴다(크기가 기대와 다르면 거짓 — 손상 원소).
Result<bool> CutoutReadVertices(Span<const uint8> bytes, usize expected,
                                Array<Vec2>& out) noexcept {
    if (bytes.Size() != expected * sizeof(Vec2)) {
        return Result<bool>::Success(false);
    }

    if (auto resized = out.TryResize(expected); !resized) {
        return Result<bool>::Failure(resized.Error());
    }

    if (expected != 0) {
        platform::MemoryCopy(out.Data(), bytes.Data(), bytes.Size());
    }

    return Result<bool>::Success(true);
}

#endif

} // namespace

PlumeCutoutCook::PlumeCutoutCook(Allocator& allocator) noexcept
    : allocator_(&allocator), jobs_(allocator) {
}

Result<void> PlumeCutoutCook::CollectEmitter(const CookContext& context,
                                             ObjectHandle emitterHandle) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    auto borrowed = registry.Resolve<PlumeEmitter>(access, emitterHandle);
    if (!borrowed) {
        return CutoutCookFail(context, AssetDiagnosticCode::None, borrowed.Error());
    }

    auto emitter = borrowed.Value().Get();
    if (!emitter) {
        return CutoutCookFail(context, AssetDiagnosticCode::None, emitter.Error());
    }

    const ObjectRefArray<PlumeEmitterVersion>& versions = emitter.Value()->versions;
    for (usize versionIndex = 0; versionIndex < versions.Size(); ++versionIndex) {
        auto versionBorrow = registry.Resolve<PlumeEmitterVersion>(access, versions[versionIndex]);
        auto version = versionBorrow ? versionBorrow.Value().Get()
                                     : Result<PlumeEmitterVersion*>::Failure(versionBorrow.Error());
        if (!version) {
            return CutoutCookFail(context, AssetDiagnosticCode::None, version.Error());
        }

        const ObjectRefArray<PlumeRendererProperties>& renderers = version.Value()->renderers;
        for (usize rendererIndex = 0; rendererIndex < renderers.Size(); ++rendererIndex) {
            const ObjectHandle rendererHandle = renderers[rendererIndex];
            if (rendererHandle.IsNull() || Has(rendererHandle)) {
                continue;
            }

            auto rendererBorrow = registry.Resolve<PlumeRendererProperties>(access, rendererHandle);
            auto renderer = rendererBorrow
                                ? rendererBorrow.Value().Get()
                                : Result<PlumeRendererProperties*>::Failure(rendererBorrow.Error());
            if (!renderer) {
                return CutoutCookFail(context, AssetDiagnosticCode::None, renderer.Error());
            }

            const PlumeSpriteRendererProperties* sprite = renderer.Value()->AsSprite();
            if (sprite == nullptr) {
                continue;
            }

            PlumeCutoutCookJob job(*allocator_);
            if (!CutoutFramesOf(sprite->subImageSize.x, job.framesX) ||
                !CutoutFramesOf(sprite->subImageSize.y, job.framesY) ||
                static_cast<int64>(job.framesX) * job.framesY > PlumeCutoutMaxFrames) {
                return CutoutCookFail(context, AssetDiagnosticCode::None,
                                      ErrorCode::InvalidArgument);
            }

            job.renderer = rendererHandle;
            job.texture = sprite->cutoutTexture.Handle();
            job.ignoreSubUv = sprite->cutoutIgnoreSubUv;
            job.vertexCount = sprite->boundingMode;
            job.alphaThreshold = sprite->alphaThreshold;
            job.opacitySource = sprite->opacitySourceMode;
            if (auto pushed = jobs_.TryPushBack(Move(job)); !pushed) {
                return CutoutCookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }
    }

    return Result<void>::Success();
#else
    (void)emitterHandle;
    return CutoutCookFail(context, AssetDiagnosticCode::None, ErrorCode::Unsupported);
#endif
}

bool PlumeCutoutCook::Has(ObjectHandle renderer) const noexcept {
    for (const PlumeCutoutCookJob& job : jobs_) {
        if (job.renderer == renderer) {
            return true;
        }
    }

    return false;
}

Result<void> PlumeCutoutCook::Bake(CookContext& context) noexcept {
    for (PlumeCutoutCookJob& job : jobs_) {
        // 텍스처가 없으면 쿠킹 값은 빈 배열이다(UE CacheDerivedData가 비운다).
        if (job.texture.IsNull()) {
            continue;
        }

        if (auto baked = BakeJob(context, job); !baked) {
            return baked;
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeCutoutCook::BakeJob(CookContext& context, PlumeCutoutCookJob& job) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    Allocator& allocator = *allocator_;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    auto packageId = OutermostPackageId(registry, access, job.texture);
    if (!packageId) {
        return CutoutCookFail(context, AssetDiagnosticCode::MissingDependency, packageId.Error());
    }

    auto outermost = registry.GetOutermost(access, job.texture);
    if (!outermost) {
        return CutoutCookFail(context, AssetDiagnosticCode::MissingDependency, outermost.Error(),
                              packageId.Value());
    }

    const bool samePackage = outermost.Value() == context.package;
    auto bulkSource = CutoutTextureBulk(context, samePackage, packageId.Value());
    if (!bulkSource) {
        return CutoutCookFail(context, AssetDiagnosticCode::MissingDependency, bulkSource.Error(),
                              packageId.Value());
    }

    // 텍스처 원본 사본이다(Borrow는 이 블록 안).
    TextureSource source;
    {
        auto borrowed = registry.Resolve<Texture>(access, job.texture);
        auto texture =
            borrowed ? borrowed.Value().Get() : Result<Texture*>::Failure(borrowed.Error());
        if (!texture || texture.Value() == nullptr) {
            const ErrorCode error = texture ? ErrorCode::NotFound : texture.Error();
            return CutoutCookFail(context, AssetDiagnosticCode::MissingDependency, error,
                                  packageId.Value());
        }

        source = texture.Value()->source;
    }

    const int32 frames = job.framesX * job.framesY;
    if (source.format == TextureSourceFormat::Invalid || source.bulk.IsEmpty() ||
        source.bulk.rawBytes == 0) {
        // 원본이 없다 — 기본 사각형이다(UE Source.IsValid() 거짓 갈래).
        if (auto made = MakePlumeCutoutDefaultFrames(frames, job.vertexCount, job.vertices);
            !made) {
            return CutoutCookFail(context, AssetDiagnosticCode::None, made.Error());
        }

        return Result<void>::Success();
    }

    // 원본 모양·크기 검사(UE는 크기를 check로 단언한다 — Plume은 진단).
    if (source.numSlices != 1 || source.numLayers != 1) {
        return CutoutCookFail(context, AssetDiagnosticCode::InvalidSource,
                              ErrorCode::InvalidArgument, packageId.Value());
    }

    if (source.bulk.rawBytes !=
        TextureSourceBytes(source.format, source.sizeX, source.sizeY, 1, source.numMips, false)) {
        return CutoutCookFail(context, AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData,
                              packageId.Value());
    }

    const int32 bakeX = job.ignoreSubUv ? 1 : job.framesX;
    const int32 bakeY = job.ignoreSubUv ? 1 : job.framesY;
    const usize perFrame = job.vertexCount == PlumeCutoutVertexCount::Four ? CutoutFourVertexCount
                                                                           : CutoutEightVertexCount;
    const usize expected = static_cast<usize>(bakeX * bakeY) * perFrame;
    NuggetCache* nuggets = context.nuggets;
    ContentHash key{};
    Array<Vec2> hit(allocator);
    bool hasHit = false;
    bool hitCorrupt = false;
    ContentHash hitDigest{};
    PlumeCutoutBakeResult hitResult;
    if (nuggets != nullptr) {
        auto made = CutoutNuggetKey(*nuggets, source, job, bakeX, bakeY);
        if (!made) {
            return CutoutCookFail(context, AssetDiagnosticCode::None, made.Error());
        }

        key = made.Value();
        NuggetCacheGetResult got = nuggets->Get(NuggetCacheGet{NuggetBucketPlume, key});
        if (got.failed && nuggets->IsRequired()) {
            return CutoutCookFail(context, AssetDiagnosticCode::None,
                                  got.error != ErrorCode::None ? got.error : ErrorCode::IoError);
        }

        if (!got.failed && got.status == NuggetStatus::Hit) {
            hitDigest = got.digest;
            const NuggetValue* value = nullptr;
            const NuggetValue* warnings = nullptr;
            for (const NuggetValue& candidate : got.values) {
                if (candidate.id == CutoutValueId) {
                    value = &candidate;
                } else if (candidate.id == CutoutWarningsValueId) {
                    warnings = &candidate;
                }
            }

            if (value != nullptr && warnings != nullptr &&
                CutoutReadWarnings(warnings->bytes.View(), hitResult)) {
                auto read = CutoutReadVertices(value->bytes.View(), expected, hit);
                if (!read) {
                    return CutoutCookFail(context, AssetDiagnosticCode::None, read.Error());
                }

                hasHit = read.Value();
            }

            hitCorrupt = !hasHit;
        }
    }

    Array<Vec2> baked(allocator);
    PlumeCutoutBakeResult bakeResult;
    if (hasHit && !context.verifyNuggets) {
        baked = Move(hit);
        bakeResult = hitResult;
    } else {
        auto bulk = bulkSource.Value()->ReadBulk(source.bulk);
        if (!bulk) {
            return CutoutCookFail(context, AssetDiagnosticCode::None, bulk.Error(),
                                  packageId.Value());
        }

        PlumeCutoutBakeInput input;
        input.format = source.format;
        input.sizeX = source.sizeX;
        input.sizeY = source.sizeY;
        input.mip0 = bulk.Value();
        input.subImagesX = bakeX;
        input.subImagesY = bakeY;
        input.vertexCount = job.vertexCount;
        input.alphaThreshold = job.alphaThreshold;
        input.opacitySource = job.opacitySource;
        auto result = BakePlumeCutout(input, baked);
        if (!result) {
            return CutoutCookFail(context, AssetDiagnosticCode::None, result.Error(),
                                  packageId.Value());
        }

        bakeResult = result.Value();
        if (hasHit && (!CutoutSameBytes(CutoutBytes(baked), CutoutBytes(hit)) ||
                       bakeResult.unsupportedFormat != hitResult.unsupportedFormat ||
                       bakeResult.degenerateFrames != hitResult.degenerateFrames)) {
            return CutoutCookFail(context, AssetDiagnosticCode::NuggetMismatch,
                                  ErrorCode::InvalidArgument);
        }

        if (nuggets != nullptr && !hasHit) {
            // 손상 적중은 치우고 다시 넣는다(치우지 않으면 Conflict).
            if (hitCorrupt) {
                (void)nuggets->Reject(NuggetBucketPlume, key, hitDigest);
            }

            Array<NuggetValue> values(allocator);
            if (auto reserved = values.TryReserve(2); !reserved) {
                return CutoutCookFail(context, AssetDiagnosticCode::None, reserved.Error());
            }

            uint8 warningBytes[CutoutWarningsBytes] = {};
            CutoutWarningsOf(bakeResult, warningBytes);
            const Span<const uint8> parts[2] = {
                CutoutBytes(baked), Span<const uint8>(warningBytes, CutoutWarningsBytes)};
            const uint32 ids[2] = {CutoutValueId, CutoutWarningsValueId};
            for (usize part = 0; part < 2; ++part) {
                NuggetValue value(allocator);
                value.id = ids[part];
                if (auto copied = value.bytes.TryAppend(parts[part]); !copied) {
                    return CutoutCookFail(context, AssetDiagnosticCode::None, copied.Error());
                }

                if (auto pushed = values.TryPushBack(Move(value)); !pushed) {
                    return CutoutCookFail(context, AssetDiagnosticCode::None, pushed.Error());
                }
            }

            const NuggetCachePutResult stored = nuggets->Put(NuggetCachePut{
                NuggetBucketPlume, key, Span<NuggetValue>(values.Data(), values.Size())});
            if (stored.failed && nuggets->IsRequired()) {
                return CutoutCookFail(context, AssetDiagnosticCode::None,
                                      stored.error != ErrorCode::None ? stored.error
                                                                      : ErrorCode::IoError);
            }
        }
    }

    // 처리기 경고는 굽든 적중하든 같게 낸다(경고 칸이 너겟에 함께 있다).
    if (bakeResult.unsupportedFormat) {
        if (auto warned = CutoutCookWarn(context, AssetDiagnosticCode::PlumeCutoutUnsupportedFormat,
                                         packageId.Value(), static_cast<uint32>(source.format));
            !warned) {
            return CutoutCookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    if (bakeResult.degenerateFrames > 0) {
        if (auto warned =
                CutoutCookWarn(context, AssetDiagnosticCode::PlumeCutoutDegenerateHull,
                               packageId.Value(), static_cast<uint32>(bakeResult.degenerateFrames));
            !warned) {
            return CutoutCookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    if (!job.ignoreSubUv) {
        job.vertices = Move(baked);
        return Result<void>::Success();
    }

    // 1 × 1로 구운 프레임을 SubUV 프레임 수만큼 되풀이한다(UE CacheDerivedData).
    job.vertices.Clear();
    if (auto reserved = job.vertices.TryReserve(static_cast<usize>(frames) * baked.Size());
        !reserved) {
        return CutoutCookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    for (int32 frame = 0; frame < frames; ++frame) {
        if (auto appended = job.vertices.TryAppend(baked.View()); !appended) {
            return CutoutCookFail(context, AssetDiagnosticCode::None, appended.Error());
        }
    }

    return Result<void>::Success();
#else
    (void)job;
    return CutoutCookFail(context, AssetDiagnosticCode::None, ErrorCode::Unsupported);
#endif
}

Result<void> PlumeCutoutCook::SwapRange(const CookContext& context, usize count,
                                        usize& swapped) noexcept {
    swapped = 0;
    for (; swapped < count; ++swapped) {
        PlumeCutoutCookJob& job = jobs_[swapped];
        auto borrowed = context.registry->ResolveForWrite<PlumeSpriteRendererProperties>(
            context.access, job.renderer);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        Array<Vec2> held = Move(value.Value()->cutoutVertices);
        value.Value()->cutoutVertices = Move(job.vertices);
        job.vertices = Move(held);
    }

    return Result<void>::Success();
}

Result<void> PlumeCutoutCook::Exchange(const CookContext& context) noexcept {
    usize swapped = 0;
    auto exchanged = SwapRange(context, jobs_.Size(), swapped);
    if (!exchanged) {
        // 앞쪽 렌더러는 이미 바뀌었다 — 그만큼 되돌리고 알린다.
        usize restored = 0;
        (void)SwapRange(context, swapped, restored);
        return CutoutCookFail(context, AssetDiagnosticCode::None, exchanged.Error());
    }

    return Result<void>::Success();
}

Result<void> PlumeCutoutCook::Restore(const CookContext& context) noexcept {
    usize swapped = 0;
    if (auto restored = SwapRange(context, jobs_.Size(), swapped); !restored) {
        return CutoutCookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks
