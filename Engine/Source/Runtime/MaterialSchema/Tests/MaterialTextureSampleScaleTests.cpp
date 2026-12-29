#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialTextureSampleScale.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 머티리얼의 텍스처 표본 배율과 그 검사의 시험이다(Docs/Design/TextureStreaming 5.7.6절 2)·4)).
using namespace rocks;
using namespace rocks::material;

namespace rocks::material_texture_sample_scale_tests_file {

constexpr float Infinite = platform::PlatformMath::Infinity<float>();

MaterialTextureSample SampleOf(uint32 texture, MaterialTextureSampleKind kind) noexcept {
    MaterialTextureSample sample;
    sample.texture = texture;
    sample.kind = kind;
    return sample;
}

// slopes를 배율로 바꾼다. 인수는 없다.
double ScaleOf(const float (&slopes)[MaterialTextureSampleSlopes]) noexcept {
    MaterialTextureSample sample = SampleOf(0, MaterialTextureSampleKind::Measured);
    for (uint32 index = 0; index < MaterialTextureSampleSlopes; ++index) {
        sample.slopes[index] = slopes[index];
    }

    return MaterialTextureSampleScale(sample, {}, {}, {});
}

bool Near(double value, double expected) noexcept {
    const double difference = value - expected;
    const double allowed = expected * 1.0e-6;
    return difference <= allowed && difference >= -allowed;
}

// slot 둘과 파라미터 둘을 가진 머티리얼의 온전한 목록이다. 시험이 하나씩 망가뜨린다.
struct SampleList {
    SampleList() noexcept : samples(allocator), factors(allocator) {
        MaterialTextureSample first = SampleOf(0, MaterialTextureSampleKind::Measured);
        first.uvChannel = 7;
        first.slopes[0] = 1.0f;
        first.slopes[3] = 1.0f;
        first.factorCount = MaxMaterialTextureSampleFactors;
        MaterialTextureSample second = first;
        second.uvChannel = 0;
        second.firstFactor = 1;
        ready = samples.TryPushBack(first).IsOk() && samples.TryPushBack(second).IsOk() &&
                samples.TryPushBack(SampleOf(1, MaterialTextureSampleKind::Unmeasured)).IsOk();
        for (uint32 index = 0; index <= MaxMaterialTextureSampleFactors; ++index) {
            MaterialTextureSampleFactor factor;
            factor.parameter = index % 2;
            factor.component = static_cast<uint8>(index % MaterialParameterComponents);
            factor.row = index == 0 ? 1 : 2;
            ready = ready && factors.TryPushBack(factor).IsOk();
        }
    }

    ErrorCode Check(usize slots = 2, usize parameters = 2) const noexcept {
        auto valid =
            ValidateMaterialTextureSamples(samples.View(), factors.View(), slots, parameters);
        return valid ? ErrorCode::None : valid.Error();
    }

    SystemAllocator allocator;
    Array<MaterialTextureSample> samples;
    Array<MaterialTextureSampleFactor> factors;
    bool ready = false;
};

template <typename Edit>
bool Rejects(Edit edit) noexcept {
    SampleList list;
    edit(list);
    return list.ready && list.Check() == ErrorCode::CorruptData;
}

} // namespace rocks::material_texture_sample_scale_tests_file

using namespace rocks::material_texture_sample_scale_tests_file;

// 배율은 행렬의 작은 특이값이다. 매우 크거나 작은 계수에서도 자릿수를 잃지 않는다.
TEST(MaterialTextureSampleScale_SmallestSingularValue) {
    CHECK(Near(ScaleOf({1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f}), 1.0));
    CHECK(Near(ScaleOf({0.0f, -3.0f, 5.0f, 0.0f, 0.0f, 0.0f}), 3.0));
    // 45도 돌린 뒤 한 축만 줄인 행렬이다.
    CHECK(Near(ScaleOf({4.0f, 4.0f, -1.0f, 1.0f, 0.0f, 0.0f}), 1.4142135623731));
    // 셋째 행도 센다: (U, 0, V)와 (U, V, V).
    CHECK(Near(ScaleOf({1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 2.0f}), 1.0));
    CHECK(Near(ScaleOf({2.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f}), 1.4142135623731));
    // 큰 축이 수천만 배여도 작은 축의 값이 남는다.
    CHECK(Near(ScaleOf({4.7e7f, 0.0f, 0.0f, 0.33f, 0.0f, 0.0f}), 0.33f));
    CHECK(Near(ScaleOf({1.0e-12f, 0.0f, 0.0f, 1.0e-12f, 0.0f, 0.0f}), 1.0e-12));
    CHECK(Near(ScaleOf({1.0e15f, 0.0f, 0.0f, 1.0e15f, 0.0f, 0.0f}), 1.0e15));
    CHECK(ScaleOf({0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}) == 0.0);
    CHECK(ScaleOf({1.0f, 2.0f, 2.0f, 4.0f, 0.0f, 0.0f}) == 0.0);
}

// 재지 않은 표본과, 손상됐거나 셰이더가 유한한 값을 얻지 못하는 인수는 0이다.
TEST(MaterialTextureSampleScale_Factors) {
    SystemAllocator allocator;
    Array<MaterialParameterInfo> parameters(allocator);
    REQUIRE((parameters.TryEmplaceBack(allocator) && parameters.TryEmplaceBack(allocator)));
    parameters[1].defaults[0] = 6.0;
    parameters[1].defaults[2] = 2.0;
    const uint32 numbers[] = {1};
    MaterialTextureSampleFactor factors[3];
    factors[1].row = 1;
    factors[2].row = 1;
    factors[2].component = 2;
    factors[2].divides = true;
    MaterialTextureSample sample = SampleOf(0, MaterialTextureSampleKind::Measured);
    sample.slopes[0] = 1.0f;
    sample.slopes[3] = 1.0f;
    sample.factorCount = 3;
    const auto scale = [&]() noexcept {
        return MaterialTextureSampleScale(sample, factors, numbers, parameters.View());
    };
    CHECK(Near(scale(), 3.0));

    parameters[1].defaults[2] = 0.0;
    CHECK(scale() == 0.0);
    // 셰이더의 float에서는 0이다.
    parameters[1].defaults[2] = 1.0e-60;
    CHECK(scale() == 0.0);
    parameters[1].defaults[2] = Infinite;
    CHECK(scale() == 0.0);
    parameters[1].defaults[2] = 2.0;
    CHECK(Near(scale(), 3.0));
    // 두 계수가 모두 무한이면 특이값을 구하는 식이 무한 ÷ 무한이 된다.
    parameters[1].defaults[0] = Infinite;
    sample.slopes[1] = 1.0f;
    sample.slopes[2] = 1.0f;
    sample.slopes[3] = -1.0f;
    CHECK(scale() == 0.0);
    parameters[1].defaults[0] = 6.0;
    sample.slopes[1] = 0.0f;
    sample.slopes[2] = 0.0f;
    sample.slopes[3] = 1.0f;
    CHECK(Near(scale(), 3.0));

    factors[2].component = MaterialParameterComponents;
    CHECK(scale() == 0.0);
    factors[2].component = 2;
    factors[2].row = MaterialTextureSampleRows;
    CHECK(scale() == 0.0);
    factors[2].row = 1;
    factors[2].parameter = 1;
    CHECK(scale() == 0.0);
    factors[2].parameter = 0;
    CHECK(MaterialTextureSampleScale(sample, factors, numbers, parameters.View().Slice(0, 1)) ==
          0.0);
    sample.firstFactor = 1;
    CHECK(scale() == 0.0);
    sample.firstFactor = 4;
    sample.factorCount = 0;
    CHECK(scale() == 0.0);
    sample.firstFactor = 0;
    CHECK(Near(scale(), 1.0));
    sample.kind = MaterialTextureSampleKind::Unmeasured;
    CHECK(scale() == 0.0);
    sample.kind = MaterialTextureSampleKind::NotSampled;
    CHECK(scale() == 0.0);
}

// 모든 slot에 항목이 있고 slot 번호 순이며, 읽지 않거나 재지 않은 slot은 항목이 하나다.
TEST(MaterialTextureSampleScale_Validation) {
    {
        const SampleList list;
        REQUIRE(list.ready);
        CHECK(list.Check() == ErrorCode::None);
        CHECK(list.Check(3) == ErrorCode::CorruptData);
        CHECK(list.Check(1) == ErrorCode::CorruptData);
        CHECK(list.Check(2, 1) == ErrorCode::CorruptData);
        CHECK(ValidateMaterialTextureSamples({}, {}, 0, 0));
        CHECK(!ValidateMaterialTextureSamples({}, {}, 1, 0));
    }

    // 순서가 뒤집혔다. 앞 slot이 없다.
    CHECK(Rejects([](SampleList& list) noexcept {
        list.samples[1].texture = 1;
        list.samples[2].texture = 0;
    }));
    CHECK(Rejects([](SampleList& list) noexcept {
        list.samples[0].texture = 1;
        list.samples[1].texture = 1;
    }));
    CHECK(Rejects([](SampleList& list) noexcept {
        list.samples[0].texture = 1;
        list.samples[1].texture = 1;
        CHECK(list.samples.TryResize(2));
    }));
    // 같은 slot의 항목이 재지 않음이나 읽지 않음이다.
    CHECK(Rejects([](SampleList& list) noexcept { list.samples[2].texture = 0; }));
    CHECK(Rejects([](SampleList& list) noexcept {
        list.samples[0] = SampleOf(0, MaterialTextureSampleKind::Unmeasured);
    }));
    CHECK(Rejects([](SampleList& list) noexcept {
        list.samples[1] = SampleOf(0, MaterialTextureSampleKind::NotSampled);
    }));
    CHECK(Rejects([](SampleList& list) noexcept {
        list.samples[2].kind = static_cast<MaterialTextureSampleKind>(3);
    }));
    CHECK(Rejects([](SampleList& list) noexcept { list.samples[0].uvChannel = 8; }));
    CHECK(Rejects([](SampleList& list) noexcept { list.samples[0].slopes[5] = Infinite; }));
    CHECK(Rejects([](SampleList& list) noexcept { list.samples[2].factorCount = 1; }));
    CHECK(Rejects([](SampleList& list) noexcept { list.samples[1].firstFactor = 2; }));
    CHECK(Rejects([](SampleList& list) noexcept {
        list.samples[1].firstFactor = ~0u;
        list.samples[1].factorCount = 2;
    }));
    CHECK(Rejects([](SampleList& list) noexcept { list.factors[0].parameter = 2; }));
    CHECK(Rejects([](SampleList& list) noexcept {
        list.factors[0].component = MaterialParameterComponents;
    }));
    CHECK(Rejects(
        [](SampleList& list) noexcept { list.factors[0].row = MaterialTextureSampleRows; }));
    // 한 행의 인수가 다섯이다.
    CHECK(Rejects([](SampleList& list) noexcept {
        list.factors[0].row = 2;
        list.samples[0].factorCount = MaxMaterialTextureSampleFactors + 1;
    }));
}
