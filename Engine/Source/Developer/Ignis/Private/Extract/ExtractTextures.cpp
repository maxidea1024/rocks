#include "../Bulk/BakeBulk.h"
#include "../Texture/BakeTextureBuild.h"
#include "../Texture/BakeTextureInput.h"
#include "Cache/BakeExtractCache.h"
#include "Cache/NoteRead.h"
#include "Cache/SolvedTexture.h"
#include "CopyUnsavedBulks.h"
#include "ExtractGameLane.h"
#include "ExtractParallel.h"
#include "ExtractState.h"
#include "LightValues.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Texture/BakeCube.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <Texture/TextureLightProfile.generated.h>
#include <Texture/TextureLightProfile.h>
#include <TextureTools/TextureBuild.h>
#include <World/Lights/LightProfileBrightness.h>

// 텍스처 풀기 단계다(Docs/Design/Ignis 14.8.4절 "텍스처 풀기" — 결정 IGD39·IGD41): 고른 하늘의
// cube와 광원의 IES·source texture를 창구에서 열어 유효 설정과 bulk의 자리를 받아 두고, 읽기·빌드·
// 풀기·다시 표본은 텍스처 단위로 나눠 돈다(scheduler가 있으면 — 결과는 같다).
// 원본이 있으면 쿠킹과 같은 빌드에서 손실 부호화만 뺀 값을, 없으면 쿠킹 첫 mip을 풀고 IGN023을
// 낸다. 검사· 읽기·빌드와 cube 표본은 머티리얼 텍스처와 같은 함수(Private/Texture)를 쓴다.
namespace rocks::bake_extract {

namespace extract_textures {

namespace {

// RGBA32F texel 하나의 byte 수다.
constexpr uint64 TexelBytes = 4 * sizeof(float);
// 하늘 범위다(UE bClampToFP16 — 처리 cube는 FP16, MaxHalfFloat).
constexpr float SkyHalfMax = 65504.0f;
// 텍스처를 쓰는 곳이다.
enum class TextureUse : uint8 {
    Sky,
    Ies,
    LightSource,
};

// 하늘·IES·source texture는 쿠킹 view로 읽은 첫 mip만 쓴다.
constexpr bake_texture::BakeTextureOptions FirstMipOptions{TextureLinearChannels::Swizzled, true};

// IGN030 detail이다(위 설명).
uint64 TextureFailureDetail(uint64 texture,
                            const bake_texture::BakeTextureFailure& failure) noexcept {
    return texture | (static_cast<uint64>(failure.cause) << DiagnosticCauseShift);
}

// 풀 텍스처 하나다(에셋 단위 — 같은 에셋을 같은 곳에 쓰는 광원은 한 job을 나눈다). 창구에서 해석
// 정보와 bulk의 자리를 받아 두므로 읽기·빌드·풀기는 Registry 객체를 만지지 않는다.
struct TextureJob : SolvedTexture {
    explicit TextureJob(Allocator& allocator) noexcept
        : SolvedTexture(allocator), lights(allocator), bulks(allocator) {
    }

    TextureJob(TextureJob&&) noexcept = default;
    TextureJob& operator=(TextureJob&&) noexcept = default;

    TextureUse use = TextureUse::Sky;
    // 이 텍스처를 쓰는 광원 번호다(LightAt의 번호 — 하늘이면 비어 있다).
    Array<uint32> lights;
    AssetId asset;
    // 다시 표본한 면이 작업 byte 상한을 넘는 하늘이다. 열지 않는다.
    bool isTooLarge = false;
    // 읽을 bulk다.
    Array<bake_bulk::BakeBulk> bulks;
    // BakeExtractCache::textures의 키다.
    ContentHash key{};
};

// 대표 객체 형이 칸 형(하늘 TextureCube, IES TextureLightProfile, source texture Texture2D — UE)과
// 다르면 job.failure다. IES는 에셋 밝기도 읽는다.
Result<void> ReadAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle object, TextureJob& job) noexcept {
    if (job.use == TextureUse::Sky) {
        auto cube = registry.Resolve<TextureCube>(access, object);
        return cube ? Result<void>::Success() : job.failure.Report(cube.Error());
    }

    if (job.use == TextureUse::LightSource) {
        auto texture = registry.Resolve<Texture2D>(access, object);
        return texture ? Result<void>::Success() : job.failure.Report(texture.Error());
    }

    auto profile = registry.Resolve<TextureLightProfile>(access, object);
    if (!profile) {
        return job.failure.Report(profile.Error());
    }

    auto value = profile.Value().Get();
    if (!value) {
        return job.failure.Report(value.Error());
    }

    job.brightness.present = true;
    job.brightness.brightness = value.Value()->brightness;
    job.brightness.textureMultiplier = value.Value()->textureMultiplier;
    return Result<void>::Success();
}

// 텍스처 패키지 하나를 열어 job을 채운다(창구의 일). 열 수 없거나 타입이 다르면 job.failure다.
Result<void> OpenTexture(ExtractState& state, ExtractGame& game, TextureJob& job) noexcept {
    ObjectRegistry& registry = game.packages.Registry();
    const ObjectAccessContext access = game.packages.Access();
    auto opened = game.Open(job.asset);
    if (!opened) {
        return job.failure.Report(opened.Error());
    }

    auto representative = registry.FindChild(access, opened.Value(), "");
    if (!representative) {
        return job.failure.Report(representative.Error());
    }

    if (auto read = ReadAsset(registry, access, representative.Value(), job);
        !read || job.failure.failed) {
        return read;
    }

    if (auto described = bake_texture::DescribeBakeTexture(
            state.allocator, game.packages, state.profile, representative.Value(), job.source);
        !described) {
        return described;
    }

    if (job.source.failure.failed) {
        job.failure = job.source.failure;
        return Result<void>::Success();
    }

    return bake_texture::LocateBakeTexture(game.packages, job.source, FirstMipOptions, job.bulks);
}

// 텍스처를 열고, 읽은 판과 기댄 에셋을 적는다.
Result<void> ReadTexture(ExtractState& state, ExtractGame& game, TextureJob& job) noexcept {
    if (auto opened = OpenTexture(state, game, job); !opened) {
        return opened;
    }

    if (auto noted = NoteRead(state, game, job.asset, job.dependencies); !noted) {
        return noted;
    }

    return NoteRead(state, game, job.source.compositePackage, job.dependencies);
}

// NaN·음수를 0으로 둔다.
float NonNegative(float value) noexcept {
    return value > 0.0f ? value : 0.0f;
}

// 하늘 범위와 half 반올림이다(14.8.4절 범위): scale을 곱해 [0, 65504]로 자르고 half로 반올림한 뒤
// 1/scale을 곱한다(32F가 아니면 scale = 1).
float SkyChannel(float value, float scale) noexcept {
    const float scaled = NonNegative(value) * scale;
    const float clamped = scaled < SkyHalfMax ? scaled : SkyHalfMax;
    return Float16::FromFloat(clamped).ToFloat() / scale;
}

// 하늘 광원 다시 표본 인자다.
struct SkyParams {
    float angleDegrees = 0.0f;
    uint32 resolution = 0;
    bool lowerHemisphereIsBlack = false;
    LinearColor lowerHemisphereColor = LinearColor::Black();
};

// 하늘 cube를 목표 한 변으로 다시 표본한다(14.8.4절 하늘 다시 표본 — UE
// CopyCubemapToCubeFaceColorPS: 첫 mip bilinear → 하반구 섞기 → a = 1 → 범위).
Result<void> ResampleSky(Allocator& allocator, TextureJob& job, const SkyParams& params) noexcept {
    const uint32 target = params.resolution;
    Array<LinearColor> faces(allocator);
    if (auto resized =
            faces.TryResize(static_cast<usize>(target) * target * bake_texture::BakeCubeFaces);
        !resized) {
        return resized;
    }

    const bake_texture::BakeTexture& cube = job.texture;
    const double radians = math::DegreesToRadians(static_cast<double>(params.angleDegrees));
    const double sine = math::Sin(radians);
    const double cosine = math::Cos(radians);
    const double step = 2.0 / target;
    const LinearColor& lower = params.lowerHemisphereColor;
    for (uint32 face = 0; face < bake_texture::BakeCubeFaces; ++face) {
        for (uint32 y = 0; y < target; ++y) {
            for (uint32 x = 0; x < target; ++x) {
                const double u = (x + 0.5) * step - 1.0;
                const double v = (y + 0.5) * step - 1.0;
                const Vec3d direction = bake_texture::BakeCubeDirection(face, u, v);
                // UE: (x cos θ − y sin θ, x sin θ + y cos θ, z).
                const Vec3d rotated(direction.x * cosine - direction.y * sine,
                                    direction.x * sine + direction.y * cosine, direction.z);
                LinearColor color = bake_texture::SampleBakeCubeMip(
                    cube.texels.Data(), cube.mips[0].sizeX, bake_texture::BakeCubePointOf(rotated),
                    bake_texture::BakeTextureFilter::Bilinear);
                if (params.lowerHemisphereIsBlack && rotated.z < 0.0) {
                    color.r += (lower.r - color.r) * lower.a;
                    color.g += (lower.g - color.g) * lower.a;
                    color.b += (lower.b - color.b) * lower.a;
                }

                faces[(static_cast<usize>(face) * target + y) * target + x] =
                    LinearColor(color.r, color.g, color.b, 1.0f);
            }
        }
    }

    // 32F 원본은 UE 렌더러처럼 배율로 줄였다 되돌린다. 배율은 다시 표본·하반구 섞기를 마친 FP32
    // cube의 최대 성분으로 정한다(UE ComputeSpecifiedCubemapColorScale — 목표 해상도 cube).
    float scale = 1.0f;
    if (job.source.format == graphics::PixelFormat::RGBA32Float) {
        float maximum = 0.0f;
        for (const LinearColor& texel : faces) {
            maximum = math::Max(maximum,
                                math::Max(NonNegative(texel.r),
                                          math::Max(NonNegative(texel.g), NonNegative(texel.b))));
        }

        scale = maximum > SkyHalfMax ? SkyHalfMax / maximum : 1.0f;
    }

    for (LinearColor& texel : faces) {
        texel = LinearColor(SkyChannel(texel.r, scale), SkyChannel(texel.g, scale),
                            SkyChannel(texel.b, scale), 1.0f);
    }

    job.faces = Move(faces);
    job.resolution = target;
    job.texture = bake_texture::BakeTexture(allocator);
    return Result<void>::Success();
}

// job의 bulk를 읽어 첫 mip을 빌드(또는 풀기)한다.
Result<void> BuildJob(ExtractState& state, TextureJob& job) noexcept {
    bake_texture::BakeTextureInput input(state.allocator);
    if (auto read = bake_texture::ReadBakeTextureInput(state.lane, job.source, FirstMipOptions,
                                                       job.bulks.View(), input, job.failure);
        !read || job.failure.failed) {
        return read;
    }

    return bake_texture::BuildBakeTexture(state.allocator, job.source, input, FirstMipOptions,
                                          job.texture, job.failure);
}

// job 하나를 빌드하고 하늘이면 다시 표본한다(나눠 돌 수 있다 — job 밖을 바꾸지 않는다).
ErrorCode SolveJob(ExtractState& state, TextureJob& job, const SkyParams& sky) noexcept {
    auto built = BuildJob(state, job);
    // 복사해 둔 byte는 더 쓰지 않는다.
    job.bulks.Reset();
    if (!built) {
        return built.Error();
    }

    if (job.failure.failed) {
        return ErrorCode::None;
    }

    // 하늘은 cube, 나머지는 2D 한 장이어야 한다(클래스와 쿠킹 데이터의 차원이 다를 수 있다).
    const material::IrTextureKind expected = job.use == TextureUse::Sky
                                                 ? material::IrTextureKind::TextureCube
                                                 : material::IrTextureKind::Texture2D;
    if (job.texture.kind != expected) {
        job.failure.Set();
        return ErrorCode::None;
    }

    if (job.use != TextureUse::Sky) {
        return ErrorCode::None;
    }

    auto resampled = ResampleSky(state.allocator, job, sky);
    return resampled ? ErrorCode::None : resampled.Error();
}

ErrorCode RunJob(ExtractState& state, TextureJob& job, const SkyParams& sky) noexcept {
    const ErrorCode error = job.failure.failed ? ErrorCode::None : SolveJob(state, job, sky);
    job.isComplete = error == ErrorCode::None;
    return error;
}

// 하늘 목표 면 byte가 작업 byte 상한 안인지다(6 t² × RGBA32F — 넘침 없이).
bool SkyWithinWorkingBytes(uint32 resolution) noexcept {
    const uint64 side = resolution;
    return side * side <= TextureBuildMaxWorkingBytes / (bake_texture::BakeCubeFaces * TexelBytes);
}

usize LightCount(const ExtractState& state) noexcept {
    return state.lights.Size() + state.skyOnlyLights.Size();
}

// 굽는 광원 다음에 하늘 전용 광원이 온다.
LightRecord& LightAt(ExtractState& state, usize index) noexcept {
    const usize baked = state.lights.Size();
    return index < baked ? state.lights[index] : state.skyOnlyLights[index - baked];
}

// 광원 light가 asset을 use로 쓴다고 적는다(같은 에셋이면 한 job을 나눈다). 빈 에셋은 넘어간다.
Result<void> AddLightTexture(ExtractState& state, Array<TextureJob>& jobs, TextureUse use,
                             const AssetId& asset, uint32 light) noexcept {
    if (asset.IsNull()) {
        return Result<void>::Success();
    }

    for (TextureJob& job : jobs) {
        if (job.use == use && job.asset == asset) {
            return job.lights.TryPushBack(light);
        }
    }

    TextureJob job(state.allocator);
    job.use = use;
    job.asset = asset;
    if (auto pushed = job.lights.TryPushBack(light); !pushed) {
        return pushed;
    }

    return jobs.TryPushBack(Move(job));
}

// 풀 job을 모은다: 쓸 수 있는 고른 하늘 하나와, 광원이 쓰는 텍스처 에셋마다다.
Result<void> CollectJobs(ExtractState& state, Array<TextureJob>& jobs) noexcept {
    if (!state.skies.IsEmpty() && state.skies[0].usable && !state.skies[0].isCaptured) {
        TextureJob job(state.allocator);
        job.use = TextureUse::Sky;
        job.asset = state.skies[0].cubemap;
        if (!SkyWithinWorkingBytes(math::Max(state.skies[0].cubemapResolution, 1u))) {
            job.failure.Set();
            job.isTooLarge = true;
        }

        if (auto pushed = jobs.TryPushBack(Move(job)); !pushed) {
            return pushed;
        }
    }

    for (usize index = 0; index < LightCount(state); ++index) {
        const LightRecord& light = LightAt(state, index);
        const uint32 number = static_cast<uint32>(index);
        if (auto added = AddLightTexture(state, jobs, TextureUse::Ies, light.ies, number); !added) {
            return added;
        }

        if (auto added =
                AddLightTexture(state, jobs, TextureUse::LightSource, light.sourceTexture, number);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 고른 하늘의 다시 표본 인자다.
SkyParams SkyParamsOf(const ExtractState& state) noexcept {
    SkyParams sky;
    if (!state.skies.IsEmpty()) {
        const SkyRecord& record = state.skies[0];
        sky.angleDegrees = record.cubemapAngle;
        sky.resolution = math::Max(record.cubemapResolution, 1u);
        sky.lowerHemisphereIsBlack = record.sky.lowerHemisphereIsBlack;
        sky.lowerHemisphereColor = record.sky.lowerHemisphereColor;
    }

    return sky;
}

Result<ContentHash> KeyOf(const TextureJob& job, const SkyParams& sky) noexcept {
    NuggetKeyWriter writer;
    writer.WriteGuid(job.asset.value);
    writer.WriteU32(static_cast<uint32>(job.use));
    if (job.use == TextureUse::Sky) {
        writer.WriteF32(sky.angleDegrees);
        writer.WriteU32(sky.resolution);
        writer.WriteBool(sky.lowerHemisphereIsBlack);
        writer.WriteF32(sky.lowerHemisphereColor.r);
        writer.WriteF32(sky.lowerHemisphereColor.g);
        writer.WriteF32(sky.lowerHemisphereColor.b);
        writer.WriteF32(sky.lowerHemisphereColor.a);
    }

    return writer.Finish();
}

// 간직한 것이 있으면 job에 넣고, 이 장면이 쓰지 않는 것은 버린다. 하늘은 다시 표본 인자마다
// 따로라서 버리지 않으면 하늘을 돌리는 동안 쌓인다.
Result<void> TakeKept(ExtractState& state, Array<TextureJob>& jobs, const SkyParams& sky) noexcept {
    if (state.cache == nullptr) {
        return Result<void>::Success();
    }

    for (TextureJob& job : jobs) {
        if (job.isTooLarge) {
            continue;
        }

        auto key = KeyOf(job, sky);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        job.key = key.Value();
        Optional<SolvedTexture> kept = state.cache->textures.Take(job.key);
        if (!kept.HasValue()) {
            ++state.cache->made.textures;
            continue;
        }

        static_cast<SolvedTexture&>(job) = Move(kept.Value());
        if (auto noted = NoteKept(state, job.dependencies.View()); !noted) {
            return noted;
        }
    }

    state.cache->textures.Clear();
    return Result<void>::Success();
}

// 푼 것을 간직한다. 추출이 도중에 멈춰도 마친 것은 남긴다.
void KeepJobs(ExtractState& state, Array<TextureJob>& jobs) noexcept {
    if (state.cache == nullptr) {
        return;
    }

    for (TextureJob& job : jobs) {
        if (job.isComplete && !job.isTooLarge && !job.failure.isPassing) {
            state.cache->textures.Keep(job.key, Move(static_cast<SolvedTexture&>(job)));
        }
    }
}

// job마다 텍스처를 열어 검사하고, 파일에 없는 bulk를 복사한다.
Result<void> OpenJobs(ExtractState& state, Array<TextureJob>& jobs) noexcept {
    auto opened = state.lane.RunEach(
        ExtractJobKind::ReadTexture, jobs.Size(), [&](ExtractGame& game, usize index) noexcept {
            TextureJob& job = jobs[index];
            return job.isComplete || job.isTooLarge ? Result<void>::Success()
                                                    : ReadTexture(state, game, job);
        });
    if (!opened) {
        return opened;
    }

    Array<bake_bulk::BakeBulk*> bulks(state.allocator);
    for (TextureJob& job : jobs) {
        for (bake_bulk::BakeBulk& bulk : job.bulks) {
            if (auto pushed = bulks.TryPushBack(&bulk); !pushed) {
                return pushed;
            }
        }
    }

    return CopyUnsavedBulks(state.lane, ExtractJobKind::ReadTexture, bulks.View());
}

// 빌드·풀기·다시 표본을 돈다(scheduler가 있으면 job 단위로 나눠서).
Result<void> RunJobs(ExtractState& state, Array<TextureJob>& jobs, const SkyParams& sky) noexcept {
    return RunExtractTasks(state, jobs.Size(), [&](usize index) noexcept {
        TextureJob& job = jobs[index];
        return job.isComplete ? ErrorCode::None : RunJob(state, job, sky);
    });
}

// 하늘 job 결과를 넣고 진단을 낸다.
Result<void> ApplySky(ExtractState& state, TextureJob& job) noexcept {
    SkyRecord& record = state.skies[0];
    if (job.failure.failed) {
        record.usable = false;
        state.hasPassingFailure = state.hasPassingFailure || job.failure.isPassing;
        return AddDiagnostic(state, IgnisDiagnosticCode::ReferencedTextureMissing,
                             IgnisDiagnosticSeverity::Error, record.component, record.sky.key,
                             TextureFailureDetail(SkyTextureDetail, job.failure));
    }

    if (job.source.cooked) {
        if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::TextureSourceMissing,
                                       IgnisDiagnosticSeverity::Warning, record.component,
                                       record.sky.key, SkyTextureDetail);
            !added) {
            return added;
        }
    }

    record.sky.resolution = job.resolution;
    if (state.cache != nullptr) {
        // job의 것은 간직한다.
        return record.sky.faces.TryAppend(job.faces.View());
    }

    record.sky.faces = Move(job.faces);
    return Result<void>::Success();
}

// IES 테이블(첫 채널)을 넣는다. 밝기는 SetIesBrightness가 다시 계산한다.
Result<void> SetIesProfile(ExtractState& state, const TextureJob& job,
                           LightRecord& record) noexcept {
    record.iesBrightness = job.brightness;
    BakeIesProfile& profile = record.light.iesProfile.Emplace(state.allocator);
    const Array<LinearColor>& texels = job.texture.texels;
    profile.width = job.texture.mips[0].sizeX;
    profile.height = job.texture.mips[0].sizeY;
    if (auto resized = profile.values.TryResize(texels.Size()); !resized) {
        return resized;
    }

    for (usize texel = 0; texel < texels.Size(); ++texel) {
        profile.values[texel] = texels[texel].r;
    }

    return Result<void>::Success();
}

// rect 광원의 source texture를 넣는다. 음수와 NaN은 빛이 될 수 없어 0으로 둔다.
Result<void> SetSourceTexture(ExtractState& state, const TextureJob& job,
                              LightRecord& record) noexcept {
    BakeLightImage& image = record.light.sourceTexture.Emplace(state.allocator);
    const Array<LinearColor>& texels = job.texture.texels;
    image.width = job.texture.mips[0].sizeX;
    image.height = job.texture.mips[0].sizeY;
    image.scale = record.sourceTextureScale;
    image.offset = record.sourceTextureOffset;
    if (auto resized = image.texels.TryResize(texels.Size()); !resized) {
        return resized;
    }

    for (usize texel = 0; texel < texels.Size(); ++texel) {
        image.texels[texel] = Vec3(NonNegative(texels[texel].r), NonNegative(texels[texel].g),
                                   NonNegative(texels[texel].b));
    }

    return Result<void>::Success();
}

// 광원 텍스처 job의 결과를 그 에셋을 쓰는 광원마다 넣고 진단을 낸다.
Result<void> ApplyLightTexture(ExtractState& state, const TextureJob& job) noexcept {
    const bool isIes = job.use == TextureUse::Ies;
    const uint64 detail = isIes ? IesTextureDetail : LightSourceTextureDetail;
    for (const uint32 index : job.lights) {
        LightRecord& record = LightAt(state, index);
        if (job.failure.failed) {
            state.hasPassingFailure = state.hasPassingFailure || job.failure.isPassing;
            if (auto added =
                    AddDiagnostic(state, IgnisDiagnosticCode::ReferencedTextureMissing,
                                  IgnisDiagnosticSeverity::Error, record.component,
                                  record.light.key, TextureFailureDetail(detail, job.failure));
                !added) {
                return added;
            }

            continue;
        }

        if (job.source.cooked) {
            if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::TextureSourceMissing,
                                           IgnisDiagnosticSeverity::Warning, record.component,
                                           record.light.key, detail);
                !added) {
                return added;
            }
        }

        if (auto applied =
                isIes ? SetIesProfile(state, job, record) : SetSourceTexture(state, job, record);
            !applied) {
            return applied;
        }
    }

    return Result<void>::Success();
}

// IES를 쓰는 광원의 밝기를 그 텍스처의 밝기로 다시 계산한다.
Result<void> SetIesBrightness(ExtractState& state, const Array<TextureJob>& jobs) noexcept {
    Array<uint32> lights(state.allocator);
    for (const TextureJob& job : jobs) {
        if (job.use != TextureUse::Ies || job.failure.failed) {
            continue;
        }

        if (auto appended = lights.TryAppend(job.lights.View()); !appended) {
            return appended;
        }
    }

    return state.lane.RunEach(
        ExtractJobKind::ReadComponent, lights.Size(), [&](ExtractGame& game, usize index) noexcept {
            LightRecord& record = LightAt(state, lights[index]);
            auto brightness = LightBrightness(game.world, record.component, record.iesBrightness);
            if (!brightness) {
                return Result<void>::Failure(ListedObjectError(brightness.Error()));
            }

            record.light.brightness = brightness.Value();
            return Result<void>::Success();
        });
}

// 텍스처를 풀어 하늘과 광원에 넣는다.
Result<void> SolveJobs(ExtractState& state, Array<TextureJob>& jobs) noexcept {
    const SkyParams sky = SkyParamsOf(state);
    if (auto taken = TakeKept(state, jobs, sky); !taken) {
        return taken;
    }

    if (auto opened = OpenJobs(state, jobs); !opened) {
        return opened;
    }

    if (auto ran = RunJobs(state, jobs, sky); !ran) {
        return ran;
    }

    for (TextureJob& job : jobs) {
        auto applied =
            job.use == TextureUse::Sky ? ApplySky(state, job) : ApplyLightTexture(state, job);
        if (!applied) {
            return applied;
        }
    }

    return SetIesBrightness(state, jobs);
}

} // namespace

} // namespace extract_textures

Result<void> ResolveTextures(ExtractState& state) noexcept {
    using namespace extract_textures;
    Array<TextureJob> jobs(state.allocator);
    if (auto collected = CollectJobs(state, jobs); !collected) {
        return collected;
    }

    auto solved = SolveJobs(state, jobs);
    KeepJobs(state, jobs);
    return solved;
}

} // namespace rocks::bake_extract
