#include "../Texture/BakeCube.h"
#include "../Texture/BakeTextureBuild.h"
#include "ExtractState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Object/ObjectRegistry.h>
#include <Task/ParallelFor.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <Texture/TextureLightProfile.generated.h>
#include <Texture/TextureLightProfile.h>
#include <TextureTools/TextureBuild.h>

// 텍스처 풀기 단계다(Docs/Design/Ignis 14.8.4절 "텍스처 풀기" — 결정 IGD39·IGD41): 고른 하늘의
// cube와 광원 IES 텍스처를 게임 스레드에서 열어 빌드 입력(원본·합성 byte와 유효 설정)을 복사해
// 두고, 빌드·풀기·다시 표본은 텍스처 단위로 나눠 돈다(scheduler가 있으면 — 결과는 같다). 원본이
// 있으면 쿠킹과 같은 빌드에서 손실 부호화만 뺀 값을, 없으면 쿠킹 첫 mip을 풀고 IGN023을 낸다. 검사·
// 읽기·빌드와 cube 표본은 머티리얼 텍스처와 같은 함수(Private/Texture)를 쓴다.
namespace rocks::bake_extract {

namespace extract_textures {

namespace {

// IGN023·IGN030 detail이다: 1 하늘 cube, 2 IES 텍스처. IGN030은 위 32bit에 원인
// AssetDiagnosticCode를 둔다.
constexpr uint64 SkyTextureDetail = 1;
constexpr uint64 IesTextureDetail = 2;
constexpr uint32 CauseShift = 32;
// RGBA32F texel 하나의 byte 수다.
constexpr uint64 TexelBytes = 4 * sizeof(float);
// 하늘 범위다(UE bClampToFP16 — 처리 cube는 FP16, MaxHalfFloat).
constexpr float SkyHalfMax = 65504.0f;
// 하늘·IES는 쿠킹 view로 읽은 첫 mip만 쓴다.
constexpr bake_texture::BakeTextureOptions FirstMipOptions{TextureLinearChannels::Swizzled, true};

// IGN030 detail이다(위 설명).
uint64 TextureFailureDetail(uint64 texture,
                            const bake_texture::BakeTextureFailure& failure) noexcept {
    return texture | (static_cast<uint64>(failure.cause) << CauseShift);
}

// 풀 텍스처 하나다(에셋 단위 — 같은 IES 에셋을 쓰는 광원은 한 job을 나눈다). 게임 스레드가 빌드
// 입력과 해석 정보를 복사해 두므로 빌드·풀기는 Registry 객체를 만지지 않는다.
struct TextureJob {
    explicit TextureJob(Allocator& allocator) noexcept
        : lights(allocator), source(allocator), input(allocator), texture(allocator),
          faces(allocator) {
    }

    TextureJob(TextureJob&&) noexcept = default;
    TextureJob& operator=(TextureJob&&) noexcept = default;

    // 하늘 cube인지(거짓이면 lights의 IES)다.
    bool sky = false;
    Array<uint32> lights;
    // 텍스처 값이 필요한지다(하늘, 또는 IES 테이블을 쓰는 국소 광원이 있을 때). 거짓이면 IES
    // 에셋 밝기만 읽는다(Directional — 빌드·풀기 없음).
    bool needsTexels = false;
    AssetId asset;
    // 쓸 수 없는 까닭이다(IGN030 — cause는 원인 진단 코드).
    bake_texture::BakeTextureFailure failure;
    // IES 에셋 밝기다(TextureLightProfile).
    BakeIesBrightness brightness;
    // 검사 결과(source.cooked면 IGN023)와 게임 스레드가 복사한 byte, 푼 첫 mip이다.
    bake_texture::BakeTextureSource source;
    bake_texture::BakeTextureInput input;
    bake_texture::BakeTexture texture;
    // 다시 표본한 하늘 면(한 변 resolution)이다.
    Array<LinearColor> faces;
    uint32 resolution = 0;
};

// 하늘 cube인지 보거나 IES 에셋 밝기를 읽는다. 대표 객체 형이 칸 형(하늘 TextureCube, IES
// TextureLightProfile — UE)과 다르면 job.failure다.
Result<void> ReadAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle object, TextureJob& job) noexcept {
    if (job.sky) {
        auto cube = registry.Resolve<TextureCube>(access, object);
        return cube ? Result<void>::Success() : job.failure.Report(cube.Error());
    }

    auto profile = registry.Resolve<TextureLightProfile>(access, object);
    if (!profile) {
        return job.failure.Report(profile.Error());
    }

    auto value = profile.Value().Get();
    if (!value) {
        return job.failure.Report(value.Error());
    }

    job.brightness.brightness = value.Value()->brightness;
    job.brightness.textureMultiplier = value.Value()->textureMultiplier;
    return Result<void>::Success();
}

// 텍스처 패키지 하나를 열어 job을 채운다(게임 스레드). 열 수 없거나 타입이 다르면 job.failure다.
Result<void> LoadTexture(ExtractState& state, TextureJob& job) noexcept {
    ObjectRegistry& registry = state.packages.Registry();
    const ObjectAccessContext access = state.packages.Access();
    auto opened = state.packages.Open(job.asset);
    if (!opened) {
        return job.failure.Report(opened.Error());
    }

    auto representative = registry.FindChild(access, opened.Value(), "");
    if (!representative) {
        return job.failure.Report(representative.Error());
    }

    if (auto read = ReadAsset(registry, access, representative.Value(), job);
        !read || job.failure.failed || !job.needsTexels) {
        return read;
    }

    if (auto described = bake_texture::DescribeBakeTexture(
            state.allocator, state.packages, state.profile, representative.Value(), job.source);
        !described) {
        return described;
    }

    if (job.source.failure.failed) {
        job.failure = job.source.failure;
        return Result<void>::Success();
    }

    return bake_texture::ReadBakeTextureInput(state.packages, job.source, FirstMipOptions,
                                              job.input, job.failure);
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

// job 하나를 빌드(또는 풀기)하고 하늘이면 다시 표본한다(나눠 돌 수 있다 — job 밖을 쓰지 않는다).
ErrorCode RunJob(Allocator& allocator, TextureJob& job, const SkyParams& sky) noexcept {
    if (auto built = bake_texture::BuildBakeTexture(allocator, job.source, job.input,
                                                    FirstMipOptions, job.texture, job.failure);
        !built) {
        return built.Error();
    }

    // 입력 byte는 더 쓰지 않는다.
    job.input = bake_texture::BakeTextureInput(allocator);
    if (job.failure.failed) {
        return ErrorCode::None;
    }

    // 하늘은 cube, IES는 2D 한 장이어야 한다(클래스와 쿠킹 데이터의 차원이 다를 수 있다).
    const material::IrTextureKind expected =
        job.sky ? material::IrTextureKind::TextureCube : material::IrTextureKind::Texture2D;
    if (job.texture.kind != expected) {
        job.failure.Set();
        return ErrorCode::None;
    }

    if (!job.sky) {
        return ErrorCode::None;
    }

    auto resampled = ResampleSky(allocator, job, sky);
    return resampled ? ErrorCode::None : resampled.Error();
}

// 하늘 목표 면 byte가 작업 byte 상한 안인지다(6 t² × RGBA32F — 넘침 없이).
bool SkyWithinWorkingBytes(uint32 resolution) noexcept {
    const uint64 side = resolution;
    return side * side <= TextureBuildMaxWorkingBytes / (bake_texture::BakeCubeFaces * TexelBytes);
}

// 풀 job을 모은다: 쓸 수 있는 고른 하늘 하나와 IES 텍스처 에셋마다(같은 에셋의 광원은 한 job).
Result<void> CollectJobs(ExtractState& state, Array<TextureJob>& jobs) noexcept {
    if (!state.skies.IsEmpty() && state.skies[0].usable) {
        TextureJob job(state.allocator);
        job.sky = true;
        job.needsTexels = true;
        job.asset = state.skies[0].cubemap;
        if (!SkyWithinWorkingBytes(math::Max(state.skies[0].cubemapResolution, 1u))) {
            job.failure.Set();
        }

        if (auto pushed = jobs.TryPushBack(Move(job)); !pushed) {
            return pushed;
        }
    }

    for (usize index = 0; index < state.lights.Size(); ++index) {
        const AssetId ies = state.lights[index].ies;
        if (ies.IsNull()) {
            continue;
        }

        TextureJob* found = nullptr;
        for (TextureJob& job : jobs) {
            if (!job.sky && job.asset == ies) {
                found = &job;
                break;
            }
        }

        if (found == nullptr) {
            TextureJob job(state.allocator);
            job.asset = ies;
            if (auto pushed = jobs.TryPushBack(Move(job)); !pushed) {
                return pushed;
            }

            found = &jobs[jobs.Size() - 1];
        }

        if (auto pushed = found->lights.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }

        found->needsTexels = found->needsTexels || state.lights[index].iesTable;
    }

    for (TextureJob& job : jobs) {
        if (job.failure.failed) {
            continue;
        }

        if (auto loaded = LoadTexture(state, job); !loaded) {
            return loaded;
        }
    }

    return Result<void>::Success();
}

// 빌드·풀기·다시 표본을 돈다(scheduler가 있으면 job 단위로 나눠서).
Result<void> RunJobs(ExtractState& state, Array<TextureJob>& jobs) noexcept {
    SkyParams sky;
    if (!state.skies.IsEmpty()) {
        const SkyRecord& record = state.skies[0];
        sky.angleDegrees = record.cubemapAngle;
        sky.resolution = math::Max(record.cubemapResolution, 1u);
        sky.lowerHemisphereIsBlack = record.sky.lowerHemisphereIsBlack;
        sky.lowerHemisphereColor = record.sky.lowerHemisphereColor;
    }

    const auto run = [&](TextureJob& job) noexcept -> ErrorCode {
        return job.failure.failed || !job.needsTexels ? ErrorCode::None
                                                      : RunJob(state.allocator, job, sky);
    };

    if (state.scheduler == nullptr) {
        for (TextureJob& job : jobs) {
            if (const ErrorCode error = run(job); error != ErrorCode::None) {
                return Result<void>::Failure(error);
            }
        }

        return Result<void>::Success();
    }

    return ParallelFor(*state.scheduler, state.allocator, jobs.Size(),
                       [&](usize begin, usize end) noexcept -> ErrorCode {
                           for (usize index = begin; index < end; ++index) {
                               if (const ErrorCode error = run(jobs[index]);
                                   error != ErrorCode::None) {
                                   return error;
                               }
                           }

                           return ErrorCode::None;
                       });
}

// 하늘 job 결과를 넣고 진단을 낸다(게임 스레드).
Result<void> ApplySky(ExtractState& state, TextureJob& job) noexcept {
    SkyRecord& record = state.skies[0];
    if (job.failure.failed) {
        record.usable = false;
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
    record.sky.faces = Move(job.faces);
    return Result<void>::Success();
}

// IES job 결과를 그 에셋을 쓰는 광원마다 넣고 진단을 낸다(게임 스레드).
Result<void> ApplyIes(ExtractState& state, const TextureJob& job) noexcept {
    for (const uint32 index : job.lights) {
        LightRecord& record = state.lights[index];
        if (job.failure.failed) {
            if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::ReferencedTextureMissing,
                                           IgnisDiagnosticSeverity::Error, record.component,
                                           record.light.key,
                                           TextureFailureDetail(IesTextureDetail, job.failure));
                !added) {
                return added;
            }

            continue;
        }

        if (job.source.cooked) {
            if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::TextureSourceMissing,
                                           IgnisDiagnosticSeverity::Warning, record.component,
                                           record.light.key, IesTextureDetail);
                !added) {
                return added;
            }
        }

        record.light.iesBrightness.Emplace(job.brightness);
        if (!record.iesTable) {
            continue;
        }

        // 테이블은 첫 채널(R)의 width × height다.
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
    }

    return Result<void>::Success();
}

} // namespace

} // namespace extract_textures

Result<void> ResolveTextures(ExtractState& state) noexcept {
    Array<extract_textures::TextureJob> jobs(state.allocator);
    if (auto collected = extract_textures::CollectJobs(state, jobs); !collected) {
        return collected;
    }

    if (auto ran = extract_textures::RunJobs(state, jobs); !ran) {
        return ran;
    }

    for (extract_textures::TextureJob& job : jobs) {
        auto applied = job.sky ? extract_textures::ApplySky(state, job)
                               : extract_textures::ApplyIes(state, job);
        if (!applied) {
            return applied;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_extract
