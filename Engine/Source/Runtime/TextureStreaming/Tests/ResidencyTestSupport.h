#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <TextureStreaming/ResidencyPlanner.h>

// 상주 계획 시험이 함께 쓰는 도구다(Docs/Design/TextureStreaming 4장).
namespace rocks::streaming::residency_test {

inline constexpr uint64 Mebibyte = 1024ull * 1024;

// 1024×1024 텍스처의 mip 수와 늘 상주하는 꼬리의 mip 수다.
inline constexpr uint32 AllMips = 11;
inline constexpr uint32 TailMips = 4;

template <class T>
bool FailsWith(const Result<T>& result, ErrorCode expected) noexcept {
    return !result && result.Error() == expected;
}

// 여유분 없이 풀 바이트를 그대로 예산으로 쓰는 설정이다.
inline ResidencySettings PoolOf(uint64 bytes) noexcept {
    ResidencySettings settings;
    settings.poolBytes = bytes;
    settings.marginBytes = 0;
    return settings;
}

// 정사각형 텍스처다. 가장 작은 mip이 unit 바이트이고 한 단계마다 네 배다. mip 11, unit 1이면
// 1024×1024 1 byte/texel 텍스처(약 1.33 MiB)다. 크기 계수는 1이라 요구 크기가 곧 texel 수다.
inline StreamingTextureDesc SquareTexture(uint32 mips, uint32 tail = 1, uint64 unit = 1) noexcept {
    StreamingTextureDesc desc;
    desc.mipCount = mips;
    desc.residentTailMips = tail;
    desc.assetScale = 1.0f;
    uint64 level = unit;
    uint64 total = 0;
    for (uint32 index = 0; index < mips; ++index) {
        total += level;
        desc.mipBytes[index] = total;
        level *= 4;
    }

    return desc;
}

// 자리를 모르는 사용자가 쓰는 텍스처다. 기록이 없어도 늘 모든 mip을 바란다.
inline StreamingTextureDesc UsedAnywhere(StreamingTextureDesc desc) noexcept {
    desc.usedAnywhere = true;
    return desc;
}

// center를 가운데로 하는 한 변 2·half의 정육면체에 거리 식으로 쓰는 기록이다.
inline TextureUseDesc UseAt(double x, float texelFactor, double half = 0.0) noexcept {
    TextureUseDesc desc;
    desc.texelFactor = texelFactor;
    desc.bounds =
        Box<double>(Vector3<double>(x - half, -half, -half), Vector3<double>(x + half, half, half));
    return desc;
}

inline TextureUseDesc FixedUse(float texels) noexcept {
    TextureUseDesc desc;
    desc.kind = StreamingUseKind::FixedSize;
    desc.texelFactor = texels;
    return desc;
}

inline StreamingViewpoint ViewAt(double x, float width = 2.0f, float boost = 1.0f) noexcept {
    return StreamingViewpoint{
        .position = Vector3<double>(x, 0.0, 0.0), .sampleWidth = width, .boost = boost};
}

// 원점에서 direction(단위 벡터) 쪽으로 1 cm 떨어진 점에 쓰는 기록이다. 요구 크기가 texelFactor다.
inline TextureUseDesc UseToward(const Vector3<double>& direction, float texelFactor) noexcept {
    TextureUseDesc desc;
    desc.texelFactor = texelFactor;
    desc.bounds = Box<double>(direction, direction);
    return desc;
}

// 관찰 지점에서 direction 쪽으로 distance보다 먼 곳만 보는 절두체다.
inline ConvexVolume<double> LooksToward(const Vector3<double>& direction,
                                        double distance = 0.5) noexcept {
    ConvexVolume<double> volume;
    volume.planes[0] = Plane<double>(direction, distance);
    volume.planeCount = 1;
    return volume;
}

inline constexpr Vector3<double> Front{1.0, 0.0, 0.0};
inline constexpr Vector3<double> Back{-1.0, 0.0, 0.0};
inline constexpr Vector3<double> Side{0.0, 1.0, 0.0};
inline constexpr Vector3<double> Above{0.0, 0.0, 1.0};

// 계획 하나를 원점의 관찰 지점(가로 2 texel, 화면 크기 1)으로 돌린다. 그래서 기록의 요구 크기는
// texelFactor ÷ 거리다. 절두체가 없으므로 Look을 부르기 전에는 모든 것이 보인다.
class Fixture {
public:
    Fixture() noexcept : planner(allocator) {
        view = ViewAt(0.0);
        input.viewpoints = Span<const StreamingViewpoint>(&view, 1);
    }

    StreamingTextureHandle Add(const StreamingTextureDesc& desc) noexcept {
        return Add(desc, desc.residentTailMips);
    }

    StreamingTextureHandle Add(const StreamingTextureDesc& desc, uint32 resident) noexcept {
        auto added = planner.AddTexture(desc, resident);
        CHECK(added);
        return added ? added.Value() : StreamingTextureHandle{};
    }

    TextureUseHandle Use(StreamingTextureHandle texture, const TextureUseDesc& desc) noexcept {
        auto added = planner.AddUse(texture, desc);
        CHECK(added);
        return added ? added.Value() : TextureUseHandle{};
    }

    void Run() noexcept {
        REQUIRE(planner.Begin(input));
        Finish();
    }

    // 앞 계산에서 frames만큼 지난 뒤 direction 쪽만 보고 계산한다.
    void Look(const Vector3<double>& direction, uint32 frames = 0) noexcept {
        view.frustum = LooksToward(direction);
        input.elapsedFrames = frames;
        Run();
        input.elapsedFrames = 0;
    }

    // 시작한 계산을 끝까지 돌린다.
    void Finish() noexcept {
        for (;;) {
            auto done = planner.Advance();
            REQUIRE(done);
            if (done.Value()) {
                return;
            }
        }
    }

    TextureResidency Get(StreamingTextureHandle texture) noexcept {
        auto found = planner.FindResidency(texture);
        CHECK(found);
        return found ? found.Value() : TextureResidency{};
    }

    // Run 뒤 이상적 mip 수다.
    uint32 Ideal(StreamingTextureHandle texture) noexcept {
        Run();
        return Get(texture).idealMips;
    }

    void Configure(const ResidencySettings& settings) noexcept {
        REQUIRE(planner.SetSettings(settings));
    }

    SystemAllocator allocator;
    ResidencyPlanner planner;
    StreamingViewpoint view;
    ResidencyInput input;
};

} // namespace rocks::streaming::residency_test
