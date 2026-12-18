#include "ExtractState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/Package.h>
#include <Core/Math/MathUtility.h>
#include <Object/ObjectRegistry.h>
#include <Task/ParallelFor.h>
#include <Texture/Texture.h>
#include <Texture/TextureSource.h>
#include <TextureTools/TextureLinearDecode.h>

// 텍스처 풀기 단계다(Docs/Design/Ignis 14.8.4절 "텍스처 풀기" — 결정 IGD39): 고른 하늘의 cube와
// 광원 IES 텍스처를 게임 스레드에서 열어 byte를 복사해 두고, 풀기·다시 표본은 텍스처 단위로 나눠
// 돈다(scheduler가 있으면 — 결과는 같다). 원본이 없으면 쿠킹 데이터 mip 0을 풀고 IGN023을 낸다.
namespace rocks::bake_extract {

namespace extract_textures {

namespace {

// IGN023·IGN030 detail이다: 1 하늘 cube, 2 IES 텍스처.
constexpr uint64 SkyTextureDetail = 1;
constexpr uint64 IesTextureDetail = 2;
// cube 면 수다(+X·−X·+Y·−Y·+Z·−Z — UE 순서).
constexpr uint32 CubeFaceCount = 6;

// 진단이 아니라 실패로 돌려줄 오류다(할당 실패). 나머지 열기·풀기 오류는 IGN030으로 바꾼다.
bool IsHardFailure(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory;
}

// 풀 텍스처 하나다. 게임 스레드가 원본(또는 쿠킹 mip 0) byte와 해석 정보를 복사해 두므로 풀기는
// Registry 객체를 만지지 않는다.
struct TextureJob {
    explicit TextureJob(Allocator& allocator) noexcept : bytes(allocator), texels(allocator) {
    }

    TextureJob(TextureJob&&) noexcept = default;
    TextureJob& operator=(TextureJob&&) noexcept = default;

    // 하늘 cube인지(거짓이면 state.lights[light]의 IES)다.
    bool sky = false;
    uint32 light = 0;
    AssetId asset;
    // 쿠킹 데이터를 풀었는지(IGN023)와 쓸 수 없는지(IGN030)다.
    bool cooked = false;
    bool failed = false;
    // 원본 경로의 원본 정보·감마다.
    TextureSource source;
    TextureSourceGamma gamma = TextureSourceGamma::Linear;
    // 쿠킹 경로의 mip 0 해석 정보다(DecodeTexturePlatformMip에 넘길 값을 다시 만든다).
    TextureDimension dimension = TextureDimension::Texture2D;
    uint8 pixelFormat = 0;
    bool srgb = false;
    TextureSwizzle swizzleR = TextureSwizzle::R;
    TextureSwizzle swizzleG = TextureSwizzle::G;
    TextureSwizzle swizzleB = TextureSwizzle::B;
    TextureSwizzle swizzleA = TextureSwizzle::A;
    uint32 platformSlices = 0;
    TextureMipData mip;
    // 풀 byte(원본 mip 0 또는 쿠킹 mip 0)와 크기다.
    Array<uint8> bytes;
    uint32 sizeX = 0;
    uint32 sizeY = 0;
    uint32 slices = 0;
    // 푼 선형 texel이다(slice 순, 행 우선 — 하늘은 다시 표본한 면).
    Array<LinearColor> texels;
    uint32 resolution = 0;
};

// 쿠킹 mip 0의 byte다(따로 둔 mip bulk 또는 꼬리 bulk의 구간).
Result<Span<const uint8>> PlatformMipBytes(const Package& package,
                                           const TexturePlatformData& data) noexcept {
    const TextureMipData& mip = data.mips[0];
    if (!mip.bulk.IsEmpty()) {
        return package.BulkBytes(mip.bulk);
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

// 열린 텍스처에서 풀 byte와 해석 정보를 job에 복사한다. 쓸 수 없으면 job.failed다.
Result<void> ReadTexture(const Texture& texture, const Package& package, TextureJob& job) noexcept {
    const TextureSource& source = texture.source;
    Span<const uint8> bytes;
    if (source.format != TextureSourceFormat::Invalid && !source.bulk.IsEmpty()) {
        auto read = package.BulkBytes(source.bulk);
        if (!read) {
            if (IsHardFailure(read.Error())) {
                return Result<void>::Failure(read.Error());
            }

            job.failed = true;
            return Result<void>::Success();
        }

        bytes = read.Value();
        job.source = source;
        job.gamma = TextureSourceGammaOf(texture);
        job.sizeX = source.sizeX;
        job.sizeY = source.sizeY;
        job.slices = source.numSlices;
    } else {
        const TexturePlatformData& data = texture.platformData;
        if (data.mips.IsEmpty()) {
            job.failed = true;
            return Result<void>::Success();
        }

        auto read = PlatformMipBytes(package, data);
        if (!read) {
            if (IsHardFailure(read.Error())) {
                return Result<void>::Failure(read.Error());
            }

            job.failed = true;
            return Result<void>::Success();
        }

        bytes = read.Value();
        job.cooked = true;
        job.dimension = data.dimension;
        job.pixelFormat = data.pixelFormat;
        job.srgb = data.srgb;
        job.swizzleR = data.swizzleR;
        job.swizzleG = data.swizzleG;
        job.swizzleB = data.swizzleB;
        job.swizzleA = data.swizzleA;
        job.platformSlices = data.numSlices;
        job.mip = data.mips[0];
        job.sizeX = job.mip.sizeX;
        job.sizeY = job.mip.sizeY;
        job.slices = data.dimension == TextureDimension::Volume ? job.mip.sizeZ : data.numSlices;
    }

    // cube는 정사각형 면 여섯, IES는 slice 하나여야 한다.
    const bool shaped =
        job.sky ? job.slices == CubeFaceCount && job.sizeX == job.sizeY : job.slices == 1;
    if (!shaped || job.sizeX == 0 || job.sizeY == 0) {
        job.failed = true;
        return Result<void>::Success();
    }

    return job.bytes.TryAppend(bytes);
}

// 대표 객체를 T(하늘 TextureCube, IES Texture2D와 파생)로 읽는다. 타입이 다르면 job.failed다.
template <class T>
Result<void> ReadTyped(EditorPackageSet& packages, ObjectHandle opened, TextureJob& job) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto representative = registry.FindChild(access, opened, "");
    auto texture = representative ? registry.Resolve<T>(access, representative.Value())
                                  : Result<Borrow<T>>::Failure(representative.Error());
    auto package = registry.Resolve<Package>(access, opened);
    if (!texture || !package) {
        job.failed = true;
        return Result<void>::Success();
    }

    auto textureValue = texture.Value().Get();
    auto packageValue = package.Value().Get();
    if (!textureValue || !packageValue) {
        job.failed = true;
        return Result<void>::Success();
    }

    return ReadTexture(*textureValue.Value(), *packageValue.Value(), job);
}

// 텍스처 패키지 하나를 열어 job을 채운다(게임 스레드). 열 수 없으면 job.failed다.
Result<void> LoadTexture(EditorPackageSet& packages, TextureJob& job) noexcept {
    auto opened = packages.Open(job.asset);
    if (!opened) {
        if (IsHardFailure(opened.Error())) {
            return Result<void>::Failure(opened.Error());
        }

        job.failed = true;
        return Result<void>::Success();
    }

    return job.sky ? ReadTyped<TextureCube>(packages, opened.Value(), job)
                   : ReadTyped<Texture2D>(packages, opened.Value(), job);
}

// 면 한 변을 2 × 2 상자 평균으로 반 줄인다(여섯 면 모두).
Result<void> HalveFaces(Allocator& allocator, Array<LinearColor>& faces, uint32& size) noexcept {
    const uint32 half = size / 2;
    Array<LinearColor> next(allocator);
    if (auto resized = next.TryResize(static_cast<usize>(half) * half * CubeFaceCount); !resized) {
        return resized;
    }

    const usize sourceFace = static_cast<usize>(size) * size;
    const usize targetFace = static_cast<usize>(half) * half;
    for (uint32 face = 0; face < CubeFaceCount; ++face) {
        const LinearColor* from = faces.Data() + sourceFace * face;
        LinearColor* to = next.Data() + targetFace * face;
        for (uint32 y = 0; y < half; ++y) {
            for (uint32 x = 0; x < half; ++x) {
                const LinearColor& a = from[(2 * y) * size + 2 * x];
                const LinearColor& b = from[(2 * y) * size + 2 * x + 1];
                const LinearColor& c = from[(2 * y + 1) * size + 2 * x];
                const LinearColor& d = from[(2 * y + 1) * size + 2 * x + 1];
                to[y * half + x] =
                    LinearColor((a.r + b.r + c.r + d.r) * 0.25f, (a.g + b.g + c.g + d.g) * 0.25f,
                                (a.b + b.b + c.b + d.b) * 0.25f, (a.a + b.a + c.a + d.a) * 0.25f);
            }
        }
    }

    faces = Move(next);
    size = half;
    return Result<void>::Success();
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

// 면 하나에서 bilinear로 읽는다(면 안 clamp — 면 경계를 넘어 섞지 않는다).
LinearColor SampleFace(const LinearColor* face, uint32 size, double u, double v) noexcept {
    const double last = static_cast<double>(size - 1);
    const double sx = math::Clamp((u + 1.0) * 0.5 * size - 0.5, 0.0, last);
    const double sy = math::Clamp((v + 1.0) * 0.5 * size - 0.5, 0.0, last);
    const uint32 x0 = static_cast<uint32>(math::Floor(sx));
    const uint32 y0 = static_cast<uint32>(math::Floor(sy));
    const uint32 x1 = math::Min(x0 + 1, size - 1);
    const uint32 y1 = math::Min(y0 + 1, size - 1);
    const float fx = static_cast<float>(sx - x0);
    const float fy = static_cast<float>(sy - y0);
    const LinearColor& a = face[y0 * size + x0];
    const LinearColor& b = face[y0 * size + x1];
    const LinearColor& c = face[y1 * size + x0];
    const LinearColor& d = face[y1 * size + x1];
    const auto blend = [&](float pa, float pb, float pc, float pd) noexcept {
        const float top = pa + (pb - pa) * fx;
        const float bottom = pc + (pd - pc) * fx;
        return top + (bottom - top) * fy;
    };

    return LinearColor(blend(a.r, b.r, c.r, d.r), blend(a.g, b.g, c.g, d.g),
                       blend(a.b, b.b, c.b, d.b), blend(a.a, b.a, c.a, d.a));
}

// 하늘 cube를 목표 한 변으로 다시 표본하고 Z축으로 돌린다(14.8.4절 하늘 다시 표본).
Result<void> ResampleSky(Allocator& allocator, TextureJob& job, float angleDegrees,
                         uint32 target) noexcept {
    uint32 size = job.sizeX;
    while (size > target && size / 2 >= target) {
        if (auto halved = HalveFaces(allocator, job.texels, size); !halved) {
            return halved;
        }
    }

    Array<LinearColor> faces(allocator);
    if (auto resized = faces.TryResize(static_cast<usize>(target) * target * CubeFaceCount);
        !resized) {
        return resized;
    }

    const double radians = math::DegreesToRadians(static_cast<double>(angleDegrees));
    const double sine = math::Sin(radians);
    const double cosine = math::Cos(radians);
    const usize sourceFace = static_cast<usize>(size) * size;
    const double scale = 2.0 / target;
    for (uint32 face = 0; face < CubeFaceCount; ++face) {
        for (uint32 y = 0; y < target; ++y) {
            for (uint32 x = 0; x < target; ++x) {
                const double u = (x + 0.5) * scale - 1.0;
                const double v = (y + 0.5) * scale - 1.0;
                const Vec3d direction = CubeDirection(face, u, v);
                // UE CopyCubemapToCubeFaceColorPS: (x cos θ − y sin θ, x sin θ + y cos θ, z).
                const Vec3d rotated(direction.x * cosine - direction.y * sine,
                                    direction.x * sine + direction.y * cosine, direction.z);
                const FacePoint point = FaceOf(rotated);
                const LinearColor* from = job.texels.Data() + sourceFace * point.face;
                faces[(static_cast<usize>(face) * target + y) * target + x] =
                    SampleFace(from, size, point.u, point.v);
            }
        }
    }

    job.texels = Move(faces);
    job.resolution = target;
    return Result<void>::Success();
}

// job 하나를 푼다(나눠 돌 수 있다 — job 밖을 쓰지 않는다). 풀 수 없으면 job.failed다.
ErrorCode RunJob(Allocator& allocator, TextureJob& job, float angleDegrees,
                 uint32 target) noexcept {
    Result<void> decoded = Result<void>::Success();
    if (job.cooked) {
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

        decoded = DecodeTexturePlatformMip(allocator, data, 0, job.bytes.View(), job.texels);
    } else {
        decoded = DecodeTextureSourceLinear(allocator, job.source, job.gamma, job.bytes.View(),
                                            job.texels);
    }

    if (!decoded) {
        if (IsHardFailure(decoded.Error())) {
            return decoded.Error();
        }

        job.failed = true;
        return ErrorCode::None;
    }

    if (!job.sky) {
        return ErrorCode::None;
    }

    if (auto resampled = ResampleSky(allocator, job, angleDegrees, target); !resampled) {
        return resampled.Error();
    }

    return ErrorCode::None;
}

// 풀 job을 모은다: 쓸 수 있는 고른 하늘 하나와 IES 텍스처가 있는 광원마다.
Result<void> CollectJobs(ExtractState& state, Array<TextureJob>& jobs) noexcept {
    if (!state.skies.IsEmpty() && state.skies[0].usable) {
        TextureJob job(state.allocator);
        job.sky = true;
        job.asset = state.skies[0].cubemap;
        if (auto pushed = jobs.TryPushBack(Move(job)); !pushed) {
            return pushed;
        }
    }

    for (usize index = 0; index < state.lights.Size(); ++index) {
        if (state.lights[index].ies.IsNull()) {
            continue;
        }

        TextureJob job(state.allocator);
        job.light = static_cast<uint32>(index);
        job.asset = state.lights[index].ies;
        if (auto pushed = jobs.TryPushBack(Move(job)); !pushed) {
            return pushed;
        }
    }

    for (TextureJob& job : jobs) {
        if (auto loaded = LoadTexture(state.packages, job); !loaded) {
            return loaded;
        }
    }

    return Result<void>::Success();
}

// 풀기·다시 표본을 돈다(scheduler가 있으면 job 단위로 나눠서).
Result<void> RunJobs(ExtractState& state, Array<TextureJob>& jobs) noexcept {
    const float angle = state.skies.IsEmpty() ? 0.0f : state.skies[0].cubemapAngle;
    const uint32 target =
        state.skies.IsEmpty() ? 0 : math::Max(state.skies[0].cubemapResolution, 1u);
    const auto run = [&](TextureJob& job) noexcept -> ErrorCode {
        return job.failed ? ErrorCode::None : RunJob(state.allocator, job, angle, target);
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

// job 결과를 하늘·광원에 넣고 진단을 낸다(게임 스레드).
Result<void> ApplyJob(ExtractState& state, TextureJob& job) noexcept {
    const uint64 detail = job.sky ? SkyTextureDetail : IesTextureDetail;
    const ObjectHandle object =
        job.sky ? state.skies[0].component : state.lights[job.light].component;
    const LightBakeKey& key = job.sky ? state.skies[0].sky.key : state.lights[job.light].light.key;
    if (job.failed) {
        if (job.sky) {
            state.skies[0].usable = false;
        }

        return AddDiagnostic(state, IgnisDiagnosticCode::ReferencedTextureMissing,
                             IgnisDiagnosticSeverity::Error, object, key, detail);
    }

    if (job.cooked) {
        if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::TextureSourceMissing,
                                       IgnisDiagnosticSeverity::Warning, object, key, detail);
            !added) {
            return added;
        }
    }

    if (job.sky) {
        BakeSky& sky = state.skies[0].sky;
        sky.resolution = job.resolution;
        sky.faces = Move(job.texels);
        return Result<void>::Success();
    }

    // IES는 첫 채널(R)을 width × height 테이블로 담는다.
    BakeIesProfile& profile = state.lights[job.light].light.iesProfile.Emplace(state.allocator);
    profile.width = job.sizeX;
    profile.height = job.sizeY;
    if (auto resized = profile.values.TryResize(job.texels.Size()); !resized) {
        return resized;
    }

    for (usize index = 0; index < job.texels.Size(); ++index) {
        profile.values[index] = job.texels[index].r;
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
        if (auto applied = extract_textures::ApplyJob(state, job); !applied) {
            return applied;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_extract
