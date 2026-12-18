#include "ExtractState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/OutermostPackage.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Object/ObjectRegistry.h>
#include <Task/ParallelFor.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <Texture/TextureLightProfile.generated.h>
#include <Texture/TextureLightProfile.h>
#include <Texture/TextureSource.h>
#include <TextureTools/TextureBuild.h>
#include <TextureTools/TextureBuildPrepare.h>
#include <TextureTools/TextureLinearDecode.h>

#include <string.h>

// 텍스처 풀기 단계다(Docs/Design/Ignis 14.8.4절 "텍스처 풀기" — 결정 IGD39·IGD41): 고른 하늘의
// cube와 광원 IES 텍스처를 게임 스레드에서 열어 빌드 입력(원본·합성 byte와 유효 설정)을 복사해
// 두고, 빌드·풀기·다시 표본은 텍스처 단위로 나눠 돈다(scheduler가 있으면 — 결과는 같다). 원본이
// 있으면 쿠킹과 같은 빌드에서 손실 부호화만 뺀 값(BuildTextureLinear)을, 없으면 쿠킹 첫 mip을 풀고
// IGN023을 낸다.
namespace rocks::bake_extract {

namespace extract_textures {

namespace {

// IGN023·IGN030 detail이다: 1 하늘 cube, 2 IES 텍스처. IGN030은 위 32bit에 원인
// AssetDiagnosticCode를 둔다.
constexpr uint64 SkyTextureDetail = 1;
constexpr uint64 IesTextureDetail = 2;
constexpr uint32 CauseShift = 32;
// cube 면 수다(+X·−X·+Y·−Y·+Z·−Z — UE 순서).
constexpr uint32 CubeFaceCount = 6;
// RGBA32F texel 하나의 float 수다.
constexpr usize RgbaFloats = 4;
// 하늘 범위다(UE bClampToFP16 — 처리 cube는 FP16, MaxHalfFloat).
constexpr float SkyHalfMax = 65504.0f;
// 면 밖 texel의 이웃 면 대응에 쓰는 바깥 거리다(texel 반 — 대응이 이웃 면 가장자리 texel 안쪽에
// 떨어진다).
constexpr double EdgeOffsetTexels = 0.5;

// 진단이 아니라 실패로 돌려줄 오류다(할당 실패). 나머지 열기·빌드·풀기 오류는 IGN030으로 바꾼다.
bool IsHardFailure(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory;
}

// 풀 텍스처 하나다(에셋 단위 — 같은 IES 에셋을 쓰는 광원은 한 job을 나눈다). 게임 스레드가 빌드
// 입력과 해석 정보를 복사해 두므로 빌드·풀기는 Registry 객체를 만지지 않는다.
struct TextureJob {
    explicit TextureJob(Allocator& allocator) noexcept
        : lights(allocator), bytes(allocator), compositeBytes(allocator), texels(allocator) {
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
    // 쿠킹 데이터를 풀었는지(IGN023)와 쓸 수 없는지(IGN030 — cause는 원인 진단 코드)다.
    bool cooked = false;
    bool failed = false;
    uint64 cause = 0;
    // IES 에셋 밝기다(TextureLightProfile).
    BakeIesBrightness brightness;
    // 빌드 경로의 유효 설정·합성 유무와, 고른 쿠킹 형식이 32F인지(하늘 범위 규칙)다.
    TextureBuildSettings settings;
    bool composite = false;
    bool float32 = false;
    // 쿠킹 경로의 첫 mip 해석 정보다(DecodeTexturePlatformMip에 넘길 값을 다시 만든다).
    TextureDimension dimension = TextureDimension::Texture2D;
    uint8 pixelFormat = 0;
    bool srgb = false;
    TextureSwizzle swizzleR = TextureSwizzle::R;
    TextureSwizzle swizzleG = TextureSwizzle::G;
    TextureSwizzle swizzleB = TextureSwizzle::B;
    TextureSwizzle swizzleA = TextureSwizzle::A;
    uint32 platformSlices = 0;
    TextureMipData mip;
    // 빌드 원본 byte(또는 쿠킹 첫 mip byte)와 합성 원본 byte다.
    Array<uint8> bytes;
    Array<uint8> compositeBytes;
    // 푼 첫 mip이다(slice 순, 행 우선 — 하늘은 다시 표본한 면).
    Array<LinearColor> texels;
    uint32 sizeX = 0;
    uint32 sizeY = 0;
    uint32 slices = 0;
    uint32 resolution = 0;
};

void Fail(TextureJob& job, AssetDiagnosticCode cause = AssetDiagnosticCode::None) noexcept {
    job.failed = true;
    job.cause = static_cast<uint64>(cause);
}

// 쿠킹 첫 mip의 byte다(스트리밍 mip은 그 bulk의 앞 byteSize, 꼬리 mip은 꼬리 bulk 구간 — padding
// 제외).
Result<Span<const uint8>> PlatformMipBytes(const Package& package,
                                           const TexturePlatformData& data) noexcept {
    const TextureMipData& mip = data.mips[0];
    if (!mip.bulk.IsEmpty()) {
        auto bulk = package.BulkBytes(mip.bulk);
        if (!bulk) {
            return bulk;
        }

        return bulk.Value().TrySlice(0, static_cast<usize>(mip.byteSize));
    }

    if (data.tailBulk.IsEmpty()) {
        return Result<Span<const uint8>>::Failure(ErrorCode::CorruptData);
    }

    auto tail = package.BulkBytes(data.tailBulk);
    if (!tail) {
        return tail;
    }

    return tail.Value().TrySlice(static_cast<usize>(mip.tailOffset),
                                 static_cast<usize>(mip.byteSize));
}

// 원본 없는 텍스처의 쿠킹 첫 mip byte와 해석 정보를 job에 복사한다(IGN023).
Result<void> ReadCooked(const Texture& texture, const Package& package, TextureJob& job) noexcept {
    const TexturePlatformData& data = texture.platformData;
    if (data.mips.IsEmpty()) {
        Fail(job);
        return Result<void>::Success();
    }

    auto read = PlatformMipBytes(package, data);
    if (!read) {
        if (IsHardFailure(read.Error())) {
            return Result<void>::Failure(read.Error());
        }

        Fail(job);
        return Result<void>::Success();
    }

    job.cooked = true;
    job.dimension = data.dimension;
    job.pixelFormat = data.pixelFormat;
    job.float32 = data.pixelFormat == static_cast<uint8>(graphics::PixelFormat::RGBA32Float);
    job.srgb = data.srgb;
    job.swizzleR = data.swizzleR;
    job.swizzleG = data.swizzleG;
    job.swizzleB = data.swizzleB;
    job.swizzleA = data.swizzleA;
    job.platformSlices = data.numSlices;
    job.mip = data.mips[0];
    return job.bytes.TryAppend(read.Value());
}

// 원본 있는 텍스처의 빌드 입력(유효 설정·원본 byte·합성 원본 byte)을 job에 복사한다.
Result<void> ReadBuildInput(ExtractState& state, ObjectHandle texture, const Package& package,
                            const TextureSource& source, TextureJob& job) noexcept {
    ObjectRegistry& registry = state.packages.Registry();
    const ObjectAccessContext access = state.packages.Access();
    TextureBuildPreparation prepared;
    if (auto done = PrepareTextureBuild(state.allocator, registry, access, texture, state.profile,
                                        prepared);
        !done) {
        if (IsHardFailure(done.Error())) {
            return done;
        }

        Fail(job, prepared.failureCode);
        return Result<void>::Success();
    }

    // 합성 참조 패키지는 Hard·EditorOnly 닫힘째 열려 있다(EditorPackageSet). Open은 열린 것을
    // 그대로 준다. Package 포인터는 Borrow 수명 안에서만 쓴다.
    if (prepared.settings.compositeMode != TextureCompositeMode::Disabled) {
        auto packageId = OutermostPackageId(registry, access, prepared.composite);
        if (!packageId && IsHardFailure(packageId.Error())) {
            return Result<void>::Failure(packageId.Error());
        }

        auto opened = packageId && !packageId.Value().IsNull()
                          ? state.packages.Open(packageId.Value())
                          : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        if (!opened) {
            if (IsHardFailure(opened.Error())) {
                return Result<void>::Failure(opened.Error());
            }

            Fail(job, AssetDiagnosticCode::MissingDependency);
            return Result<void>::Success();
        }

        if (auto described = DescribeTextureComposite(registry, access, prepared); !described) {
            if (IsHardFailure(described.Error())) {
                return described;
            }

            Fail(job, prepared.failureCode);
            return Result<void>::Success();
        }

        auto resolved = registry.Resolve<Package>(access, opened.Value());
        if (!resolved) {
            if (IsHardFailure(resolved.Error())) {
                return Result<void>::Failure(resolved.Error());
            }

            Fail(job, AssetDiagnosticCode::MissingDependency);
            return Result<void>::Success();
        }

        auto compositePackage = resolved.Value().Get();
        if (!compositePackage) {
            Fail(job, AssetDiagnosticCode::MissingDependency);
            return Result<void>::Success();
        }

        auto read = compositePackage.Value()->BulkBytes(prepared.compositeBulk);
        if (!read) {
            if (IsHardFailure(read.Error())) {
                return Result<void>::Failure(read.Error());
            }

            Fail(job, AssetDiagnosticCode::InvalidSource);
            return Result<void>::Success();
        }

        if (auto copied = job.compositeBytes.TryAppend(read.Value()); !copied) {
            return copied;
        }

        job.composite = true;
    }

    auto read = package.BulkBytes(source.bulk);
    if (!read) {
        if (IsHardFailure(read.Error())) {
            return Result<void>::Failure(read.Error());
        }

        Fail(job, AssetDiagnosticCode::InvalidSource);
        return Result<void>::Success();
    }

    job.settings = prepared.settings;
    job.float32 = TextureBuildOutput(prepared.settings, false).pixelFormat ==
                  graphics::PixelFormat::RGBA32Float;
    return job.bytes.TryAppend(read.Value());
}

// 원본이 있으면 빌드 입력을, 없으면 쿠킹 첫 mip을 job에 복사한다(게임 스레드).
Result<void> ReadTexture(ExtractState& state, ObjectHandle object, const Texture& texture,
                         const Package& package, TextureJob& job) noexcept {
    const TextureSource& source = texture.source;
    if (source.format != TextureSourceFormat::Invalid && !source.bulk.IsEmpty() &&
        source.bulk.rawBytes != 0) {
        return ReadBuildInput(state, object, package, source, job);
    }

    return ReadCooked(texture, package, job);
}

// 텍스처 패키지 하나를 열어 job을 채운다(게임 스레드). 열 수 없거나 타입이 다르면 job.failed다.
Result<void> LoadTexture(ExtractState& state, TextureJob& job) noexcept {
    ObjectRegistry& registry = state.packages.Registry();
    const ObjectAccessContext access = state.packages.Access();
    auto opened = state.packages.Open(job.asset);
    if (!opened) {
        if (IsHardFailure(opened.Error())) {
            return Result<void>::Failure(opened.Error());
        }

        Fail(job);
        return Result<void>::Success();
    }

    auto representative = registry.FindChild(access, opened.Value(), "");
    auto package = registry.Resolve<Package>(access, opened.Value());
    if (!representative || !package) {
        Fail(job);
        return Result<void>::Success();
    }

    auto packageValue = package.Value().Get();
    if (!packageValue) {
        Fail(job);
        return Result<void>::Success();
    }

    // 대표 객체 형: 하늘 TextureCube, IES TextureLightProfile(UE 칸 형). 텍스처 포인터는 그
    // Borrow 수명 안에서만 쓴다.
    if (job.sky) {
        auto cube = registry.Resolve<TextureCube>(access, representative.Value());
        if (!cube) {
            Fail(job);
            return Result<void>::Success();
        }

        auto value = cube.Value().Get();
        if (!value) {
            Fail(job);
            return Result<void>::Success();
        }

        return ReadTexture(state, representative.Value(), *value.Value(), *packageValue.Value(),
                           job);
    }

    auto profile = registry.Resolve<TextureLightProfile>(access, representative.Value());
    if (!profile) {
        Fail(job);
        return Result<void>::Success();
    }

    auto value = profile.Value().Get();
    if (!value) {
        Fail(job);
        return Result<void>::Success();
    }

    job.brightness.brightness = value.Value()->brightness;
    job.brightness.textureMultiplier = value.Value()->textureMultiplier;
    if (!job.needsTexels) {
        return Result<void>::Success();
    }

    return ReadTexture(state, representative.Value(), *value.Value(), *packageValue.Value(), job);
}

// 면 texel 중심의 [−1, 1] 좌표에서 방향을 만든다(UE GetCubemapVector — D3D cube 배치).
Vec3d CubeDirection(uint32 face, double u, double v) noexcept {
    switch (face) {
    case 0:
        return Vec3d(1.0, -v, -u);
    case 1:
        return Vec3d(-1.0, -v, u);
    case 2:
        return Vec3d(u, 1.0, v);
    case 3:
        return Vec3d(u, -1.0, -v);
    case 4:
        return Vec3d(u, -v, 1.0);
    default:
        return Vec3d(-u, -v, -1.0);
    }
}

// 방향이 닿는 면과 그 면의 [−1, 1] 좌표다(CubeDirection의 역).
struct FacePoint {
    uint32 face = 0;
    double u = 0.0;
    double v = 0.0;
};

FacePoint FaceOf(const Vec3d& direction) noexcept {
    const double ax = math::Abs(direction.x);
    const double ay = math::Abs(direction.y);
    const double az = math::Abs(direction.z);
    if (ax >= ay && ax >= az) {
        return direction.x >= 0.0 ? FacePoint{0, -direction.z / ax, -direction.y / ax}
                                  : FacePoint{1, direction.z / ax, -direction.y / ax};
    }

    if (ay >= az) {
        return direction.y >= 0.0 ? FacePoint{2, direction.x / ay, direction.z / ay}
                                  : FacePoint{3, direction.x / ay, -direction.z / ay};
    }

    return direction.z >= 0.0 ? FacePoint{4, direction.x / az, -direction.y / az}
                              : FacePoint{5, -direction.x / az, -direction.y / az};
}

// [−1, 1] 좌표의 texel 번호다(면 안으로 자른다).
uint32 TexelIndex(double coordinate, uint32 size) noexcept {
    const double index = math::Floor((coordinate + 1.0) * 0.5 * size);
    return static_cast<uint32>(math::Clamp(index, 0.0, static_cast<double>(size - 1)));
}

// 원본 cube 첫 mip(면 한 변 size)이다.
struct SourceCube {
    const LinearColor* texels = nullptr;
    uint32 size = 0;

    const LinearColor& At(uint32 face, uint32 x, uint32 y) const noexcept {
        return texels[(static_cast<usize>(face) * size + y) * size + x];
    }
};

// 면 face의 texel (x, y)다(번호는 면 밖 한 칸까지 — D3D10 이후 cube 표본의 이음매 없는 필터). 한
// 축만 밖이면 이웃 면 가장자리 texel을 index로 대응시켜 읽는다: 그 축을 면 밖 texel 반 거리에 두고
// 다른 축은 texel 중심으로 둔 방향이 닿는 이웃 면 texel이다. 두 축 모두 밖(꼭짓점)이면 세 면
// 꼭짓점 texel의 평균이다.
LinearColor FetchTexel(const SourceCube& cube, uint32 face, int64 x, int64 y) noexcept {
    const int64 last = static_cast<int64>(cube.size) - 1;
    const bool outX = x < 0 || x > last;
    const bool outY = y < 0 || y > last;
    if (!outX && !outY) {
        return cube.At(face, static_cast<uint32>(x), static_cast<uint32>(y));
    }

    if (outX && outY) {
        const int64 cx = x < 0 ? 0 : last;
        const int64 cy = y < 0 ? 0 : last;
        const LinearColor a = cube.At(face, static_cast<uint32>(cx), static_cast<uint32>(cy));
        const LinearColor b = FetchTexel(cube, face, x, cy);
        const LinearColor c = FetchTexel(cube, face, cx, y);
        constexpr float Third = 1.0f / 3.0f;
        return LinearColor((a.r + b.r + c.r) * Third, (a.g + b.g + c.g) * Third,
                           (a.b + b.b + c.b) * Third, (a.a + b.a + c.a) * Third);
    }

    const double size = static_cast<double>(cube.size);
    const double offset = 1.0 + EdgeOffsetTexels * 2.0 / size;
    const double center = 2.0 / size;
    const double u =
        outX ? (x < 0 ? -offset : offset) : (static_cast<double>(x) + 0.5) * center - 1.0;
    const double v =
        outY ? (y < 0 ? -offset : offset) : (static_cast<double>(y) + 0.5) * center - 1.0;
    const FacePoint point = FaceOf(CubeDirection(face, u, v));
    return cube.At(point.face, TexelIndex(point.u, cube.size), TexelIndex(point.v, cube.size));
}

// 방향을 cube에서 bilinear로 읽는다(면 경계는 이웃 면과 섞는다).
LinearColor SampleCube(const SourceCube& cube, const Vec3d& direction) noexcept {
    const FacePoint point = FaceOf(direction);
    const double sx = (point.u + 1.0) * 0.5 * cube.size - 0.5;
    const double sy = (point.v + 1.0) * 0.5 * cube.size - 0.5;
    const double fx0 = math::Floor(sx);
    const double fy0 = math::Floor(sy);
    const int64 x0 = static_cast<int64>(fx0);
    const int64 y0 = static_cast<int64>(fy0);
    const float fx = static_cast<float>(sx - fx0);
    const float fy = static_cast<float>(sy - fy0);
    const LinearColor a = FetchTexel(cube, point.face, x0, y0);
    const LinearColor b = FetchTexel(cube, point.face, x0 + 1, y0);
    const LinearColor c = FetchTexel(cube, point.face, x0, y0 + 1);
    const LinearColor d = FetchTexel(cube, point.face, x0 + 1, y0 + 1);
    const auto blend = [&](float pa, float pb, float pc, float pd) noexcept {
        const float top = pa + (pb - pa) * fx;
        const float bottom = pc + (pd - pc) * fx;
        return top + (bottom - top) * fy;
    };

    return LinearColor(blend(a.r, b.r, c.r, d.r), blend(a.g, b.g, c.g, d.g),
                       blend(a.b, b.b, c.b, d.b), blend(a.a, b.a, c.a, d.a));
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
    if (auto resized = faces.TryResize(static_cast<usize>(target) * target * CubeFaceCount);
        !resized) {
        return resized;
    }

    const SourceCube cube{job.texels.Data(), job.sizeX};
    const double radians = math::DegreesToRadians(static_cast<double>(params.angleDegrees));
    const double sine = math::Sin(radians);
    const double cosine = math::Cos(radians);
    const double step = 2.0 / target;
    const LinearColor& lower = params.lowerHemisphereColor;
    for (uint32 face = 0; face < CubeFaceCount; ++face) {
        for (uint32 y = 0; y < target; ++y) {
            for (uint32 x = 0; x < target; ++x) {
                const double u = (x + 0.5) * step - 1.0;
                const double v = (y + 0.5) * step - 1.0;
                const Vec3d direction = CubeDirection(face, u, v);
                // UE: (x cos θ − y sin θ, x sin θ + y cos θ, z).
                const Vec3d rotated(direction.x * cosine - direction.y * sine,
                                    direction.x * sine + direction.y * cosine, direction.z);
                LinearColor color = SampleCube(cube, rotated);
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
    if (job.float32) {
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

    job.texels = Move(faces);
    job.resolution = target;
    return Result<void>::Success();
}

// RGBA32F 선형 byte를 texel로 옮긴다.
Result<void> CopyLinear(Span<const uint8> bytes, Array<LinearColor>& out) noexcept {
    constexpr usize TexelBytes = RgbaFloats * sizeof(float);
    if (auto resized = out.TryResize(bytes.Size() / TexelBytes); !resized) {
        return resized;
    }

    for (usize index = 0; index < out.Size(); ++index) {
        float channels[RgbaFloats];
        memcpy(channels, bytes.Data() + index * TexelBytes, TexelBytes);
        out[index] = LinearColor(channels[0], channels[1], channels[2], channels[3]);
    }

    return Result<void>::Success();
}

// 빌드 값의 첫 mip을 푼다(BuildTextureLinear — 중첩 병렬 없음).
ErrorCode BuildJob(Allocator& allocator, TextureJob& job) noexcept {
    TextureBuildResult built(allocator);
    const TextureCompositeSource composite{job.compositeBytes.View()};
    auto done = BuildTextureLinear(allocator, job.settings, job.bytes.View(), built, {},
                                   job.composite ? &composite : nullptr);
    if (!done) {
        if (IsHardFailure(done.Error())) {
            return done.Error();
        }

        Fail(job, built.failure.code);
        return ErrorCode::None;
    }

    if (built.mips.IsEmpty()) {
        Fail(job);
        return ErrorCode::None;
    }

    const TextureBuiltMip& first = built.mips[0];
    job.sizeX = first.sizeX;
    job.sizeY = first.sizeY;
    job.slices = built.numSlices;
    if (auto copied = CopyLinear(first.bytes.View(), job.texels); !copied) {
        return copied.Error();
    }

    return ErrorCode::None;
}

// 쿠킹 첫 mip을 푼다(IGN023 경로).
ErrorCode DecodeJob(Allocator& allocator, TextureJob& job) noexcept {
    TexturePlatformData data(allocator);
    data.dimension = job.dimension;
    data.pixelFormat = job.pixelFormat;
    data.srgb = job.srgb;
    data.swizzleR = job.swizzleR;
    data.swizzleG = job.swizzleG;
    data.swizzleB = job.swizzleB;
    data.swizzleA = job.swizzleA;
    data.numSlices = job.platformSlices;
    if (auto pushed = data.mips.TryPushBack(job.mip); !pushed) {
        return pushed.Error();
    }

    if (auto decoded = DecodeTexturePlatformMip(allocator, data, 0, job.bytes.View(), job.texels);
        !decoded) {
        if (IsHardFailure(decoded.Error())) {
            return decoded.Error();
        }

        Fail(job);
        return ErrorCode::None;
    }

    job.sizeX = job.mip.sizeX;
    job.sizeY = job.mip.sizeY;
    job.slices = job.dimension == TextureDimension::Volume ? job.mip.sizeZ : job.platformSlices;
    return ErrorCode::None;
}

// job 하나를 빌드(또는 풀기)하고 하늘이면 다시 표본한다(나눠 돌 수 있다 — job 밖을 쓰지 않는다).
ErrorCode RunJob(Allocator& allocator, TextureJob& job, const SkyParams& sky) noexcept {
    const ErrorCode error = job.cooked ? DecodeJob(allocator, job) : BuildJob(allocator, job);
    if (error != ErrorCode::None || job.failed) {
        return error;
    }

    // cube는 정사각형 면 여섯, IES는 slice 하나여야 한다.
    const bool shaped =
        job.sky ? job.slices == CubeFaceCount && job.sizeX == job.sizeY : job.slices == 1;
    if (!shaped || job.sizeX == 0 || job.sizeY == 0 ||
        job.texels.Size() != static_cast<usize>(job.sizeX) * job.sizeY * job.slices) {
        Fail(job);
        return ErrorCode::None;
    }

    if (!job.sky) {
        return ErrorCode::None;
    }

    if (auto resampled = ResampleSky(allocator, job, sky); !resampled) {
        return resampled.Error();
    }

    return ErrorCode::None;
}

// 하늘 목표 면 byte가 작업 byte 상한 안인지다(6 t² × RGBA32F — 넘침 없이).
bool SkyWithinWorkingBytes(uint32 resolution) noexcept {
    constexpr uint64 TexelBytes = RgbaFloats * sizeof(float);
    const uint64 side = resolution;
    return side * side <= TextureBuildMaxWorkingBytes / (CubeFaceCount * TexelBytes);
}

// 풀 job을 모은다: 쓸 수 있는 고른 하늘 하나와 IES 텍스처 에셋마다(같은 에셋의 광원은 한 job).
Result<void> CollectJobs(ExtractState& state, Array<TextureJob>& jobs) noexcept {
    if (!state.skies.IsEmpty() && state.skies[0].usable) {
        TextureJob job(state.allocator);
        job.sky = true;
        job.needsTexels = true;
        job.asset = state.skies[0].cubemap;
        if (!SkyWithinWorkingBytes(math::Max(state.skies[0].cubemapResolution, 1u))) {
            Fail(job);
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
        if (job.failed) {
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
        return job.failed || !job.needsTexels ? ErrorCode::None : RunJob(state.allocator, job, sky);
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
    if (job.failed) {
        record.usable = false;
        return AddDiagnostic(state, IgnisDiagnosticCode::ReferencedTextureMissing,
                             IgnisDiagnosticSeverity::Error, record.component, record.sky.key,
                             SkyTextureDetail | (job.cause << CauseShift));
    }

    if (job.cooked) {
        if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::TextureSourceMissing,
                                       IgnisDiagnosticSeverity::Warning, record.component,
                                       record.sky.key, SkyTextureDetail);
            !added) {
            return added;
        }
    }

    record.sky.resolution = job.resolution;
    record.sky.faces = Move(job.texels);
    return Result<void>::Success();
}

// IES job 결과를 그 에셋을 쓰는 광원마다 넣고 진단을 낸다(게임 스레드).
Result<void> ApplyIes(ExtractState& state, const TextureJob& job) noexcept {
    for (const uint32 index : job.lights) {
        LightRecord& record = state.lights[index];
        if (job.failed) {
            if (auto added =
                    AddDiagnostic(state, IgnisDiagnosticCode::ReferencedTextureMissing,
                                  IgnisDiagnosticSeverity::Error, record.component,
                                  record.light.key, IesTextureDetail | (job.cause << CauseShift));
                !added) {
                return added;
            }

            continue;
        }

        if (job.cooked) {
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
        profile.width = job.sizeX;
        profile.height = job.sizeY;
        if (auto resized = profile.values.TryResize(job.texels.Size()); !resized) {
            return resized;
        }

        for (usize texel = 0; texel < job.texels.Size(); ++texel) {
            profile.values[texel] = job.texels[texel].r;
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
