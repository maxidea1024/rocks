#include <Base/InitializerList.h>
#include <Base/TypeTraits.h>
#include <Core/Diagnostics/LogStructure.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/PostProcess/PostProcessBlending.h>
#include <World/PostProcess/PostProcessMatteBoxFlag.generated.h>
#include <World/PostProcess/PostProcessSettings.generated.h>
#include <World/PostProcess/PostProcessSettings.h>
#include <World/PostProcess/PostProcessTypes.generated.h>

// 후처리 설정 필드 표의 시험이다(Docs/Design/Renderer 51.9.2절). 리플렉션이 아는 모든 필드를 돌아
// 표에서 빠진 필드를 찾는다.
namespace {

using namespace rocks;

// 표지를 모두 켜고 값을 모두 기본과 다르게 바꾼다.
struct ChangeEveryPostProcessField {
    uint32 overrides = 0;
    uint32 values = 0;

    template <class T>
    void Field(LogStaticName name, const T& member) noexcept {
        // member는 시험이 만든 non-const 설정의 필드다.
        T& target = const_cast<T&>(member);
        if (name.View().StartsWith(StringView("override"))) {
            ++overrides;
        } else {
            ++values;
        }

        Change(target);
    }

    static void Change(bool& value) noexcept {
        value = !value;
    }

    static void Change(float& value) noexcept {
        value += 0.25f;
    }

    static void Change(int32& value) noexcept {
        value += 1;
    }

    static void Change(Vec2d& value) noexcept {
        value = value + Vec2d(0.25, 0.5);
    }

    static void Change(Vec4d& value) noexcept {
        value = Vec4d(value.x + 0.25, value.y + 0.5, value.z + 0.75, value.w + 1.0);
    }

    static void Change(LinearColor& value) noexcept {
        value = LinearColor(value.r + 0.25f, value.g + 0.5f, value.b + 0.75f, value.a + 1.0f);
    }

    static void Change(PostProcessMatteBoxFlag& value) noexcept {
        value.pitch += 10.0f;
        value.roll += 20.0f;
        value.length += 30.0f;
    }

    template <class T, usize Count>
    static void Change(T (&values)[Count]) noexcept {
        for (T& value : values) {
            Change(value);
        }
    }

    // 기본이 첫 열거자면 둘째로, 아니면 첫째로 바꾼다.
    template <class T>
    static void Change(T& value) noexcept
        requires IsEnumV<T>
    {
        value = static_cast<T>(static_cast<uint8>(value) == 0 ? 1 : 0);
    }
};

} // namespace

// 표에 없는 필드가 있으면 섞은 결과나 합친 표지가 원본과 달라진다.
TEST(PostProcessSettings_EveryFieldBlendsAndMerges) {
    PostProcessSettings changed;
    ChangeEveryPostProcessField visitor;
    GeneratedType<PostProcessSettings>::VisitFields(changed, visitor);
    CHECK(visitor.overrides > 0 && visitor.overrides == visitor.values);
    CHECK(!(changed == PostProcessSettings{}));

    PostProcessSettings result;
    OverridePostProcessSettings(result, changed, 1.0f);
    CHECK(!result.overrideBloomIntensity);
    MergePostProcessOverrides(result, changed);
    CHECK(result == changed);

    // 바꾼 값은 모두 범위 안이다.
    CHECK(IsValidPostProcessSettings(PostProcessSettings{}));
}

// 배열·색·벡터는 원소마다 섞고, 커널 캐시를 지키는 값과 방식은 그대로 바꾼다.
TEST(PostProcessSettings_NewFieldsBlendByKind) {
    PostProcessSettings source;
    source.overrideLensFlareTints = true;
    source.lensFlareTints[7] = LinearColor(0.0f, 0.0f, 0.0f, 0.0f);
    source.overrideDepthOfFieldMatteBoxFlags = true;
    source.depthOfFieldMatteBoxFlags[2].pitch = 40.0f;
    source.depthOfFieldMatteBoxFlags[2].length = 8.0f;
    source.overrideVignetteCenter = true;
    source.vignetteCenter = Vec2d(1.0, 0.0);
    source.overrideBloomConvolutionBufferScale = true;
    source.bloomConvolutionBufferScale = 0.5f;
    source.overrideDepthOfFieldBladeCount = true;
    source.depthOfFieldBladeCount = 9;
    source.overrideVignetteType = true;
    source.vignetteType = VignetteType::Oval;
    source.overrideDepthOfFieldEnabled = true;
    source.depthOfFieldEnabled = false;

    PostProcessSettings half;
    OverridePostProcessSettings(half, source, 0.5f);
    CHECK(half.lensFlareTints[7].r == 0.45f && half.lensFlareTints[7].a == 0.075f);
    CHECK(half.lensFlareTints[0].g == 0.8f);
    CHECK(half.depthOfFieldMatteBoxFlags[2].pitch == 20.0f &&
          half.depthOfFieldMatteBoxFlags[2].length == 4.0f);
    CHECK(half.vignetteCenter == Vec2d(0.75, 0.25));
    CHECK(half.bloomConvolutionBufferScale == 0.5f && half.depthOfFieldBladeCount == 9);
    CHECK(half.vignetteType == VignetteType::Oval && !half.depthOfFieldEnabled);
}

// UE ClampMin·ClampMax가 있는 새 값은 범위 밖을, 없는 값은 비유한만 거부한다.
TEST(PostProcessSettings_NewFieldRanges) {
    const auto valid = [](auto PostProcessSettings::* member, auto value) noexcept {
        PostProcessSettings settings;
        settings.*member = value;
        return IsValidPostProcessSettings(settings);
    };

    CHECK(valid(&PostProcessSettings::blueCorrection, 1.0f) &&
          !valid(&PostProcessSettings::blueCorrection, 1.5f));
    CHECK(!valid(&PostProcessSettings::sharpen, 10.5f));
    CHECK(!valid(&PostProcessSettings::vignetteSoftness, 0.0f));
    CHECK(!valid(&PostProcessSettings::vignetteSize, Vec2d(-0.5, 1.0)));
    CHECK(!valid(&PostProcessSettings::depthOfFieldBladeCount, 3) &&
          !valid(&PostProcessSettings::depthOfFieldBladeCount, 17));
    CHECK(!valid(&PostProcessSettings::pathTracingSamplesPerPixel, 0) &&
          valid(&PostProcessSettings::pathTracingSamplesPerPixel, 1 << 20));
    CHECK(!valid(&PostProcessSettings::pathTracingMaxPathIntensity, 0.5f) &&
          valid(&PostProcessSettings::pathTracingMaxPathIntensity, 65504.0f) &&
          !valid(&PostProcessSettings::pathTracingMaxPathIntensity, 65505.0f));
    CHECK(!valid(&PostProcessSettings::radiaReflectionMaxBounces, 0) &&
          valid(&PostProcessSettings::radiaReflectionMaxBounces, 8) &&
          !valid(&PostProcessSettings::radiaReflectionMaxBounces, 9));
    CHECK(!valid(&PostProcessSettings::rayTracedGiMaxBounces, 0) &&
          valid(&PostProcessSettings::rayTracedGiMaxBounces, 1) &&
          valid(&PostProcessSettings::rayTracedGiMaxBounces, 8) &&
          !valid(&PostProcessSettings::rayTracedGiMaxBounces, 9));
    CHECK(!valid(&PostProcessSettings::radiaRayLightingMode, static_cast<RadiaRayLightingMode>(4)));
    CHECK(!valid(&PostProcessSettings::vignetteType, static_cast<VignetteType>(3)));
    CHECK(!valid(&PostProcessSettings::reflectionMethod, static_cast<ReflectionMethod>(4)));

    // 강제 범위가 없는 값은 음수도 받는다.
    CHECK(valid(&PostProcessSettings::lensFlareThreshold, -1.0f));
    const float nan = platform::PlatformMath::QuietNaN<float>();
    CHECK(!valid(&PostProcessSettings::lensFlareThreshold, nan));
    CHECK(!valid(&PostProcessSettings::sceneColorTint, LinearColor(1.0f, nan, 1.0f)));

    PostProcessSettings flags;
    flags.depthOfFieldMatteBoxFlags[1].pitch = 90.5f;
    CHECK(!IsValidPostProcessSettings(flags));
    PostProcessSettings tints;
    tints.lensFlareTints[3].b = nan;
    CHECK(!IsValidPostProcessSettings(tints));
}
