// weight 병합 시험(Docs/Design/Terrain 12.1절 "병합 weight"·12.3절 UE 식 대조,
// 5.3절 3, 10.1절 TN1c).
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_merge_weight_tests_file {

namespace {

// UE 식 참조 계산(LandscapeEditLayersWeightmaps.usf를 줄마다 옮김, 표지는 UE 값 그대로).

// EWeightmapBlendMode(:20–23).
constexpr uint32 UeAdditive = 0;
constexpr uint32 UeSubtractive = 1;
constexpr uint32 UePassthrough = 2;
constexpr uint32 UeAlphaBlend = 3;
// EWeightmapTargetLayerFlags(:26–41).
constexpr uint32 UeFlagVisibilityLayer = 1u << 0;
constexpr uint32 UeFlagWeightBlended = 1u << 1;
constexpr uint32 UeFlagPremultiplied = 1u << 3;
// EWeightmapAlphaFlags(LandscapeCommon.ush:13–17).
constexpr uint32 UeAlphaAdditive = 0;
constexpr uint32 UeAlphaMin = 1u << 0;
constexpr uint32 UeAlphaMax = 1u << 1;
constexpr uint32 UeAlphaBlendFlags = UeAlphaMin | UeAlphaMax;
constexpr usize MaxReferenceLayers = 8;

struct UeTargetLayerInfo {
    uint32 flags = 0;
    int32 blendGroupIndex = -1;
};

// 한 texel의 Texture2DArray 표본: xy = PackWeight 값(16 bit 정수로 둔다), zw = PackWeightAlpha 값.
struct UeWeightSample {
    uint16 packedWeight = 0;
    uint16 packedAlpha = 0;
};

// HLSL round(정확히 반이면 짝수 쪽) — 정수 변환으로 따로 구현한다.
float UeRound(float value) noexcept {
    const float truncated = static_cast<float>(static_cast<int64>(value));
    const float lower = value < truncated ? truncated - 1.0f : truncated;
    const float fraction = value - lower;
    if (fraction != 0.5f) {
        return fraction < 0.5f ? lower : lower + 1.0f;
    }

    return (static_cast<int64>(lower) % 2 == 0) ? lower : lower + 1.0f;
}

float UeClamp(float value, float low, float high) noexcept {
    return value < low ? low : (value > high ? high : value);
}

float UeMin(float a, float b) noexcept {
    return a < b ? a : b;
}

float UeMax(float a, float b) noexcept {
    return a > b ? a : b;
}

float UeLerp(float a, float b, float t) noexcept {
    return a + t * (b - a);
}

// LandscapeCommon.ush:63–67 PackWeight.
uint16 UePackWeight(float weight) noexcept {
    return static_cast<uint16>(UeClamp(UeRound(weight * 65535.0f), 0.0f, 65535.0f));
}

// LandscapeCommon.ush:69–72 UnpackWeight(Rocks는 16 bit 정수를 그대로 읽는다 — 11.2절).
float UeUnpackWeight(uint16 packed) noexcept {
    return static_cast<float>(packed) / 65535.0f;
}

// LandscapeCommon.ush:82–90 UnpackWeightAlpha.
void UeUnpackWeightAlpha(uint16 packed, float& alpha, uint32& flags) noexcept {
    const uint32 extracted = static_cast<uint32>(packed) >> 2;
    alpha = static_cast<float>(extracted) / static_cast<float>((1 << 14) - 1);
    flags = packed & 0x3u;
}

bool UeIsPremultiplied(const UeTargetLayerInfo& info) noexcept {
    return (info.flags & UeFlagPremultiplied) != 0 && (info.flags & UeFlagVisibilityLayer) == 0;
}

bool UeIsWeightBlended(const UeTargetLayerInfo& info) noexcept {
    return (info.flags & UeFlagWeightBlended) != 0 && (info.flags & UeFlagVisibilityLayer) == 0;
}

// :131–138 PerformPremultipliedAlphaBlending.
float UePremultiplied(float previous, float current, float sum, float editAlpha) noexcept {
    return previous * (1.0f - UeMin(sum, 1.0f)) + editAlpha * current / UeMax(sum, 1.0f);
}

// :140–351 MergeEditLayerPS 한 texel.
uint16 UeMergeEditLayerPS(uint32 targetIndex, uint32 numTargets, uint32 blendMode, float editAlpha,
                          const UeTargetLayerInfo* infos, const UeWeightSample* current,
                          const uint16* previous) noexcept {
    const float previousWeight = UeUnpackWeight(previous[targetIndex]); // :146
    float finalWeight = previousWeight;
    if (blendMode != UePassthrough) { // :148
        const float currentWeight = UeUnpackWeight(current[targetIndex].packedWeight);
        float currentAlpha = 1.0f;
        uint32 currentFlags = UeAlphaAdditive;
        UeUnpackWeightAlpha(current[targetIndex].packedAlpha, currentAlpha, currentFlags);
        if (blendMode == UeSubtractive) { // :158–162
            const float finalAlpha = editAlpha * currentAlpha;
            finalWeight -= currentWeight * finalAlpha;
        } else if (UeIsPremultiplied(infos[targetIndex])) { // :166
            finalWeight = 0.0f;
            float groupSum = 0.0f;
            bool needsNonAdditiveStep = false;
            for (uint32 other = 0; other < numTargets; ++other) { // :177–223
                if (!UeIsPremultiplied(infos[other]) ||
                    infos[other].blendGroupIndex != infos[targetIndex].blendGroupIndex) {
                    continue;
                }

                const float otherWeight = UeUnpackWeight(current[other].packedWeight);
                float otherAlpha = 1.0f;
                uint32 otherFlags = UeAlphaAdditive;
                UeUnpackWeightAlpha(current[other].packedAlpha, otherAlpha, otherFlags);
                float finalOther = 0.0f; // :192–215
                if (blendMode == UeAdditive) {
                    finalOther = otherWeight * otherAlpha;
                    groupSum += finalOther * editAlpha;
                } else if (otherFlags == UeAlphaAdditive) {
                    finalOther = otherWeight * otherAlpha;
                    groupSum += finalOther * editAlpha;
                } else {
                    needsNonAdditiveStep = true;
                }

                if (other == targetIndex) {
                    finalWeight = finalOther;
                }
            }

            if (!needsNonAdditiveStep) { // :226–229
                finalWeight = UePremultiplied(previousWeight, finalWeight, groupSum, editAlpha);
            } else { // :231–312
                finalWeight = 0.0f;
                float adjustedSum = 0.0f;
                for (uint32 other = 0; other < numTargets; ++other) {
                    if (!UeIsPremultiplied(infos[other]) ||
                        infos[other].blendGroupIndex != infos[targetIndex].blendGroupIndex) {
                        continue;
                    }

                    const float otherWeight = UeUnpackWeight(current[other].packedWeight);
                    float otherAlpha = 1.0f;
                    uint32 otherFlags = UeAlphaAdditive;
                    UeUnpackWeightAlpha(current[other].packedAlpha, otherAlpha, otherFlags);
                    const float previousOther = UeUnpackWeight(previous[other]);
                    float finalOther = 0.0f;
                    // :256–274(두 분기의 식이 같아 합쳤다), :278–289.
                    if (blendMode == UeAdditive || otherFlags == UeAlphaAdditive) {
                        finalOther = otherWeight * otherAlpha;
                        finalOther =
                            UePremultiplied(previousOther, finalOther, groupSum, editAlpha);
                    } else if (otherFlags == UeAlphaBlendFlags) {
                        finalOther = UeLerp(previousOther, otherWeight, otherAlpha);
                    } else if ((otherFlags & UeAlphaMin) != 0) {
                        finalOther =
                            UeLerp(previousOther, UeMin(previousOther, otherWeight), otherAlpha);
                    } else if ((otherFlags & UeAlphaMax) != 0) {
                        finalOther =
                            UeLerp(previousOther, UeMax(previousOther, otherWeight), otherAlpha);
                    }

                    adjustedSum += finalOther;
                    if (other == targetIndex) {
                        finalWeight = finalOther;
                    }
                }

                finalWeight /= UeMax(adjustedSum, 1.0f); // :311
            }
        } else { // :315–349
            const float finalAlpha = editAlpha * currentAlpha;
            if (blendMode == UeAdditive) {
                finalWeight = previousWeight + currentWeight * finalAlpha;
            } else if (blendMode == UeAlphaBlend) {
                if (currentFlags == UeAlphaBlendFlags) {
                    finalWeight = UeLerp(previousWeight, currentWeight, finalAlpha);
                } else if ((currentFlags & UeAlphaMin) != 0) {
                    finalWeight =
                        UeLerp(previousWeight, UeMin(previousWeight, currentWeight), finalAlpha);
                } else if ((currentFlags & UeAlphaMax) != 0) {
                    finalWeight =
                        UeLerp(previousWeight, UeMax(previousWeight, currentWeight), finalAlpha);
                } else if (currentFlags == UeAlphaAdditive) {
                    finalWeight = previousWeight + currentWeight * finalAlpha;
                }
            }
        }
    }

    return UePackWeight(finalWeight);
}

// :355–394 PerformFinalWeightBlendingPS 한 texel.
uint16 UeFinalWeightBlending(uint32 targetIndex, uint32 numTargets, const UeTargetLayerInfo* infos,
                             const uint16* current) noexcept {
    float finalWeight = 0.0f;
    if (!UeIsWeightBlended(infos[targetIndex])) {
        finalWeight = UeUnpackWeight(current[targetIndex]);
    } else {
        float activeWeight = 0.0f;
        float blendedSum = 0.0f;
        for (uint32 index = 0; index < numTargets; ++index) {
            if (UeIsWeightBlended(infos[index])) {
                const float weight = UeUnpackWeight(current[index]);
                if (index == targetIndex) {
                    activeWeight = weight;
                }

                blendedSum += weight;
            }
        }

        finalWeight =
            blendedSum > 0.0f ? UeClamp(activeWeight / blendedSum, 0.0f, 1.0f) : activeWeight;
    }

    return UePackWeight(finalWeight);
}

// :400–420 PackWeightmapPS의 한 채널을 RGBA8 unorm으로 쓴다(D3D float → UNORM).
uint8 UePackWeightmapChannel(uint16 packed) noexcept {
    const float value = UeClamp(UeUnpackWeight(packed), 0.0f, 1.0f);
    return static_cast<uint8>(math::Floor(value * 255.0f + 0.5f));
}

// UE BlitWeightChannelsToUint8(LandscapeUtilsPrivate.cpp:171): 16 bit 값 · 255 / 65535(정수 내림).
uint8 UeBlitWeightToUint8(uint16 packed) noexcept {
    return static_cast<uint8>(static_cast<uint32>(packed) * 255u / 65535u);
}

// 참조 구동이 8 bit를 쓰는 방식이다.
enum class ReferenceWeightOutput : uint8 {
    // PackWeightmapPS(반올림 — 병합 처리).
    Packed,
    // 선택 렌더 읽기 BlitWeightChannelsToUint8(내림 — Collapse).
    Blit,
};

// 참조 구동: UE C++가 정하는 표지·섞기 방식(5.3절 3)과 셰이더 세 단계를 정점 하나에 돌린다. 최종
// 정규화(PerformFinalWeightBlendingPS)는 두 방식 모두 한다(UE 선택 렌더도 weight-blended 렌더러를
// 붙인다 — LandscapeEditLayers.cpp:3707–3729). 8 bit 쓰기만 output을 따른다.
void ReferenceMergeVertex(Span<const TerrainPaintLayerBlend> paintLayers,
                          Span<const TerrainWeightMergeLayer> editLayers, usize vertex,
                          uint8* outBytes,
                          ReferenceWeightOutput output = ReferenceWeightOutput::Packed) noexcept {
    REQUIRE(paintLayers.Size() <= MaxReferenceLayers);
    const uint32 count = static_cast<uint32>(paintLayers.Size());
    UeTargetLayerInfo infos[MaxReferenceLayers];
    for (uint32 index = 0; index < count; ++index) {
        const TerrainPaintLayerBlend& blend = paintLayers[index];
        if (blend.blendMethod == TerrainLayerBlendMethod::FinalWeightBlending) {
            infos[index].flags |= UeFlagWeightBlended;
        }

        if (blend.blendMethod == TerrainLayerBlendMethod::PremultipliedAlphaBlending) {
            infos[index].flags |= UeFlagPremultiplied;
            // 묶음 번호: 같은 이름의 첫 칠 layer 번호.
            for (uint32 first = 0; first <= index; ++first) {
                if (paintLayers[first].blendMethod ==
                        TerrainLayerBlendMethod::PremultipliedAlphaBlending &&
                    paintLayers[first].blendGroup == blend.blendGroup) {
                    infos[index].blendGroupIndex = static_cast<int32>(first);
                    break;
                }
            }
        }

        if (blend.hole) {
            infos[index].flags |= UeFlagVisibilityLayer;
        }
    }

    uint16 previous[MaxReferenceLayers] = {};
    uint16 next[MaxReferenceLayers] = {};
    for (const TerrainWeightMergeLayer& layer : editLayers) {
        if (!layer.visible) {
            continue;
        }

        // CopyQuadsMultiSourcePS(LandscapeEditLayersUtils.usf:180): PackWeight(w / 255),
        // PackWeightAlpha(1, NONE). 평면이 없으면 slice는 0이다.
        UeWeightSample current[MaxReferenceLayers];
        for (uint32 index = 0; index < count; ++index) {
            const TerrainWeightMergePlane& plane = layer.planes[index];
            if (plane.weights.IsEmpty()) {
                continue;
            }

            current[index].packedWeight =
                UePackWeight(static_cast<float>(plane.weights[vertex]) / 255.0f);
            current[index].packedAlpha =
                plane.alpha.IsEmpty() ? uint16{0xFFFC} : plane.alpha[vertex];
        }

        // GetEnabledTargetTypeMask: weight alpha > 0일 때만 weight, 구멍은 늘.
        const bool weightsEnabled = layer.alpha > 0.0f;
        for (uint32 index = 0; index < count; ++index) {
            uint32 blendMode = UePassthrough;
            float editAlpha = 1.0f;
            if (paintLayers[index].hole) {
                blendMode = UeAdditive;
            } else if (weightsEnabled) {
                blendMode = static_cast<uint32>(layer.planes[index].blendMode);
                editAlpha = layer.alpha;
            }

            next[index] =
                UeMergeEditLayerPS(index, count, blendMode, editAlpha, infos, current, previous);
        }

        for (uint32 index = 0; index < count; ++index) {
            previous[index] = next[index];
        }
    }

    for (uint32 index = 0; index < count; ++index) {
        next[index] = UeFinalWeightBlending(index, count, infos, previous);
    }

    for (uint32 index = 0; index < count; ++index) {
        outBytes[index] = output == ReferenceWeightOutput::Packed
                              ? UePackWeightmapChannel(next[index])
                              : UeBlitWeightToUint8(next[index]);
    }
}

// 도우미.

struct WeightTestRandom {
    uint32 state = 0x6C8E9CF5u;

    uint32 Next() noexcept {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
};

// 묶음 이름 번호다(0은 빈 이름). 시험은 NamePool 없이 서로 다른 Name 토큰만 있으면 된다.
constexpr uint64 NoGroup = 0;
constexpr uint64 GroundGroup = 1;
constexpr uint64 DetailGroup = 2;

Name MakeGroupName(uint64 group) noexcept {
    Name name;
    if (group != NoGroup) {
        name.kind = NameKind::Normal;
        name.domain = 1;
        name.id = group;
        name.displayId = group;
    }

    return name;
}

TerrainPaintLayerBlend MakeBlend(TerrainLayerBlendMethod method, uint64 group = NoGroup,
                                 bool hole = false) noexcept {
    TerrainPaintLayerBlend blend;
    blend.layerInfo.value.low = 1;
    blend.blendMethod = method;
    blend.blendGroup = MakeGroupName(group);
    blend.hole = hole;
    return blend;
}

// 정점 하나짜리 병합: 칠 layer마다 weight 하나를 돌려준다.
template <usize PaintCount, usize LayerCount>
bool MergeSingleVertex(const TerrainPaintLayerBlend (&blends)[PaintCount],
                       const TerrainWeightMergeLayer (&layers)[LayerCount],
                       uint8 (&out)[PaintCount]) noexcept {
    return static_cast<bool>(TerrainMerge::MergeWeights(Span<const TerrainPaintLayerBlend>(blends),
                                                        Span<const TerrainWeightMergeLayer>(layers),
                                                        1, Span<uint8>(out)));
}

} // namespace

// 8 bit → 16 bit 확장은 정확히 w · 257이다(UE PackWeight(w / 255)를 float로 계산해도 같다).
TEST(TerrainTools_WeightByteExpansion) {
    for (uint32 weight = 0; weight <= 255; ++weight) {
        CHECK(UePackWeight(static_cast<float>(weight) / 255.0f) == weight * 257);
    }

    // 16 bit 값을 읽어 다시 포장하면 같은 값이다(통과 칠 layer와 정규화 밖 칠 layer).
    for (uint32 value = 0; value <= 0xFFFFu; ++value) {
        if (UePackWeight(UeUnpackWeight(static_cast<uint16>(value))) != value) {
            CHECK(false);
            break;
        }
    }
}

// 표준 edit layer 하나는 8 bit weight를 그대로 낸다.
TEST(TerrainTools_WeightSingleLayerIdentity) {
    SystemAllocator allocator;
    Array<uint8> weights(allocator);
    Array<uint8> output(allocator);
    REQUIRE(weights.TryResize(256) && output.TryResize(256));
    for (usize index = 0; index < 256; ++index) {
        weights[index] = static_cast<uint8>(index);
    }

    const TerrainPaintLayerBlend blends[1] = {MakeBlend(TerrainLayerBlendMethod::None)};
    TerrainWeightMergePlane plane;
    plane.weights = Span<const uint8>(weights.Data(), weights.Size());
    TerrainWeightMergeLayer layer;
    layer.planes = Span<const TerrainWeightMergePlane>(&plane, 1);
    REQUIRE(TerrainMerge::MergeWeights(Span<const TerrainPaintLayerBlend>(blends),
                                       Span<const TerrainWeightMergeLayer>(&layer, 1), 256,
                                       output.View()));
    for (usize index = 0; index < 256; ++index) {
        CHECK(output[index] == index);
    }

    // 보이는 edit layer가 없으면 모두 0이다.
    layer.visible = false;
    REQUIRE(TerrainMerge::MergeWeights(Span<const TerrainPaintLayerBlend>(blends),
                                       Span<const TerrainWeightMergeLayer>(&layer, 1), 256,
                                       output.View()));
    for (const uint8 value : output) {
        CHECK(value == 0);
    }
}

TEST(TerrainTools_WeightAdditiveSubtractiveAndClamp) {
    const TerrainPaintLayerBlend blends[1] = {MakeBlend(TerrainLayerBlendMethod::None)};
    const uint8 base[1] = {200};
    const uint8 top[1] = {100};
    TerrainWeightMergePlane basePlane[1];
    basePlane[0].weights = Span<const uint8>(base);
    TerrainWeightMergePlane topPlane[1];
    topPlane[0].weights = Span<const uint8>(top);
    TerrainWeightMergeLayer layers[2];
    layers[0].planes = Span<const TerrainWeightMergePlane>(basePlane);
    layers[1].planes = Span<const TerrainWeightMergePlane>(topPlane);
    uint8 out[1] = {};

    // 200 + 100 → 1을 넘어 255.
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 255);

    // 200 − 100 = 100.
    topPlane[0].blendMode = TerrainWeightBlendMode::Subtractive;
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 100);

    // 100 − 200 → 0 아래라 0.
    basePlane[0].weights = Span<const uint8>(top);
    topPlane[0].weights = Span<const uint8>(base);
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 0);

    // edit layer alpha 0.5: 200 · 0.5 = 100.
    layers[1].visible = false;
    layers[0].alpha = 0.5f;
    basePlane[0].weights = Span<const uint8>(base);
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 100);

    // weight alpha 0이면 그 edit layer를 건너뛴다.
    layers[0].alpha = 0.0f;
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 0);

    // Passthrough는 앞 값 그대로다.
    layers[0].alpha = 1.0f;
    layers[1].visible = true;
    topPlane[0].weights = Span<const uint8>(top);
    topPlane[0].blendMode = TerrainWeightBlendMode::Passthrough;
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 200);
}

// edit layer마다 16 bit로 양자화한다: weight 1을 alpha 0.5로 세 번 더하면 layer마다 반올림한 값과
// 마지막에 한 번 반올림한 값의 8 bit가 다르다.
TEST(TerrainTools_WeightQuantizesPerLayer) {
    const TerrainPaintLayerBlend blends[1] = {MakeBlend(TerrainLayerBlendMethod::None)};
    const uint8 one[1] = {1};
    TerrainWeightMergePlane plane[1];
    plane[0].weights = Span<const uint8>(one);
    TerrainWeightMergeLayer layers[3];
    for (TerrainWeightMergeLayer& layer : layers) {
        layer.planes = Span<const TerrainWeightMergePlane>(plane);
        layer.alpha = 0.5f;
    }

    uint8 out[1] = {};
    REQUIRE(MergeSingleVertex(blends, layers, out));
    uint8 reference[1] = {};
    ReferenceMergeVertex(Span<const TerrainPaintLayerBlend>(blends),
                         Span<const TerrainWeightMergeLayer>(layers), 0, reference);
    CHECK(out[0] == reference[0]);

    // 양자화 없이 float로 더한 값은 다른 byte가 된다(이 경우가 차이를 가린다는 확인).
    const float unquantized = 3.0f * (257.0f / 65535.0f) * 0.5f;
    const uint8 unquantizedByte = UePackWeightmapChannel(UePackWeight(unquantized));
    CHECK(unquantizedByte != out[0]);
}

// FinalWeightBlending: 정규화는 그 방식 칠 layer끼리, 합 0이면 그대로, 구멍·None은 빠진다.
TEST(TerrainTools_WeightFinalBlending) {
    const TerrainPaintLayerBlend blends[4] = {
        MakeBlend(TerrainLayerBlendMethod::FinalWeightBlending),
        MakeBlend(TerrainLayerBlendMethod::FinalWeightBlending),
        MakeBlend(TerrainLayerBlendMethod::None),
        MakeBlend(TerrainLayerBlendMethod::FinalWeightBlending, NoGroup, true)};
    const uint8 grass[1] = {200};
    const uint8 rock[1] = {100};
    const uint8 full[1] = {255};
    TerrainWeightMergePlane planes[4];
    planes[0].weights = Span<const uint8>(grass);
    planes[1].weights = Span<const uint8>(rock);
    planes[2].weights = Span<const uint8>(full);
    planes[3].weights = Span<const uint8>(full);
    TerrainWeightMergeLayer layers[1];
    layers[0].planes = Span<const TerrainWeightMergePlane>(planes);
    uint8 out[4] = {};
    REQUIRE(MergeSingleVertex(blends, layers, out));
    // 200 / 300 → 170, 100 / 300 → 85.
    CHECK(out[0] == 170 && out[1] == 85);
    CHECK(out[2] == 255 && out[3] == 255);

    // 정규화 칠 layer가 모두 0이면 0 그대로다.
    planes[0].weights = Span<const uint8>();
    planes[1].weights = Span<const uint8>();
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 0 && out[1] == 0);
}

// PremultipliedAlphaBlending: 같은 묶음 위 layer가 칠하면 아래 값이 줄고 다른 묶음은 그대로다.
TEST(TerrainTools_WeightPremultipliedGroups) {
    const TerrainPaintLayerBlend blends[3] = {
        MakeBlend(TerrainLayerBlendMethod::PremultipliedAlphaBlending, GroundGroup),
        MakeBlend(TerrainLayerBlendMethod::PremultipliedAlphaBlending, GroundGroup),
        MakeBlend(TerrainLayerBlendMethod::PremultipliedAlphaBlending, DetailGroup)};
    const uint8 full[1] = {255};
    TerrainWeightMergePlane lower[3];
    lower[0].weights = Span<const uint8>(full);
    lower[2].weights = Span<const uint8>(full);
    TerrainWeightMergePlane upper[3];
    upper[1].weights = Span<const uint8>(full);
    TerrainWeightMergeLayer layers[2];
    layers[0].planes = Span<const TerrainWeightMergePlane>(lower);
    layers[1].planes = Span<const TerrainWeightMergePlane>(upper);
    uint8 out[3] = {};
    REQUIRE(MergeSingleVertex(blends, layers, out));
    // 위 layer의 rock 255(S = 1)가 grass를 0으로, 다른 묶음 detail은 그대로 255.
    CHECK(out[0] == 0 && out[1] == 255 && out[2] == 255);

    // 반쯤 칠하면 둘이 나눠 갖는다 — 참조 계산과 같다.
    const uint8 half[1] = {128};
    upper[1].weights = Span<const uint8>(half);
    REQUIRE(MergeSingleVertex(blends, layers, out));
    uint8 reference[3] = {};
    ReferenceMergeVertex(Span<const TerrainPaintLayerBlend>(blends),
                         Span<const TerrainWeightMergeLayer>(layers), 0, reference);
    CHECK(out[0] == reference[0] && out[1] == reference[1] && out[2] == reference[2]);
    CHECK(out[0] == 127 && out[1] == 128);
}

// 제외한 평면은 앞 값을 그대로 두고, 그 값은 묶음의 합에도 들지 않는다. Passthrough면 같은 묶음의
// 앞 값이 합에 들어 다른 칠 layer가 달라진다(15.6절).
TEST(TerrainTools_WeightExcludedPlanes) {
    const TerrainPaintLayerBlend blends[4] = {
        MakeBlend(TerrainLayerBlendMethod::PremultipliedAlphaBlending, GroundGroup),
        MakeBlend(TerrainLayerBlendMethod::PremultipliedAlphaBlending, GroundGroup),
        MakeBlend(TerrainLayerBlendMethod::None),
        MakeBlend(TerrainLayerBlendMethod::None, NoGroup, true)};
    const uint8 baseWeights[4][1] = {{153}, {102}, {77}, {255}};
    TerrainWeightMergePlane base[4];
    for (usize paint = 0; paint < 4; ++paint) {
        base[paint].weights = Span<const uint8>(baseWeights[paint]);
    }

    // 위 layer는 0번만 1로 섞고 나머지를 제외한다.
    const uint8 full[1] = {255};
    const uint16 fullAlpha[1] = {TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagAlphaBlend)};
    TerrainWeightMergePlane top[4];
    top[0].weights = Span<const uint8>(full);
    top[0].alpha = Span<const uint16>(fullAlpha);
    top[0].blendMode = TerrainWeightBlendMode::AlphaBlend;
    for (usize paint = 1; paint < 4; ++paint) {
        top[paint].blendMode = TerrainWeightBlendMode::Excluded;
    }

    TerrainWeightMergeLayer layers[2];
    layers[0].planes = Span<const TerrainWeightMergePlane>(base);
    layers[1].planes = Span<const TerrainWeightMergePlane>(top);
    uint8 out[4] = {};
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 255 && out[1] == 102 && out[2] == 77 && out[3] == 255);

    // 모두 제외하면 아무것도 바뀌지 않는다.
    top[0] = TerrainWeightMergePlane{};
    top[0].blendMode = TerrainWeightBlendMode::Excluded;
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 153 && out[1] == 102 && out[2] == 77 && out[3] == 255);
}

// 바꾸기: 8 bit로 같은 값이면 앞의 16 bit를 그대로 두고, 다르면 그 값이 된다. edit layer alpha와 칠
// layer의 섞기 방식, 구멍을 보지 않는다.
TEST(TerrainTools_WeightReplace) {
    constexpr usize Count = 256;
    constexpr float Alpha = 0.3f;
    uint8 values[Count] = {};
    for (usize index = 0; index < Count; ++index) {
        values[index] = static_cast<uint8>(index);
    }

    const TerrainPaintLayerBlend kinds[] = {
        MakeBlend(TerrainLayerBlendMethod::None),
        MakeBlend(TerrainLayerBlendMethod::PremultipliedAlphaBlending, GroundGroup),
        MakeBlend(TerrainLayerBlendMethod::None, NoGroup, true)};
    for (const TerrainPaintLayerBlend& kind : kinds) {
        const Span<const TerrainPaintLayerBlend> blends(&kind, 1);
        TerrainWeightMergePlane source;
        source.weights = Span<const uint8>(values);
        TerrainWeightMergeLayer first;
        first.planes = Span<const TerrainWeightMergePlane>(&source, 1);
        first.alpha = Alpha;
        uint8 rounded[Count] = {};
        REQUIRE(TerrainMerge::MergeUnfinishedWeights(blends, {&first, 1}, Count, rounded));

        TerrainWeightMergePlane kept;
        kept.weights = Span<const uint8>(rounded);
        kept.blendMode = TerrainWeightBlendMode::Replace;
        TerrainWeightMergeLayer replace;
        replace.planes = Span<const TerrainWeightMergePlane>(&kept, 1);
        // alpha 0은 보통 이 edit layer를 끈다.
        replace.alpha = 0.0f;
        // 끝의 빼기가 아래 자리의 차이를 드러낸다.
        TerrainWeightMergePlane top;
        top.weights = Span<const uint8>(values);
        top.blendMode =
            kind.hole ? TerrainWeightBlendMode::Additive : TerrainWeightBlendMode::Subtractive;
        TerrainWeightMergeLayer last;
        last.planes = Span<const TerrainWeightMergePlane>(&top, 1);
        last.alpha = 0.15f;
        const TerrainWeightMergeLayer plain[] = {first, last};
        const TerrainWeightMergeLayer replaced[] = {first, replace, last};
        uint8 expected[Count] = {};
        uint8 merged[Count] = {};
        REQUIRE(TerrainMerge::MergeWeights(blends, Span<const TerrainWeightMergeLayer>(plain),
                                           Count, expected));
        REQUIRE(TerrainMerge::MergeWeights(blends, Span<const TerrainWeightMergeLayer>(replaced),
                                           Count, merged));
        bool isSame = true;
        for (usize index = 0; index < Count; ++index) {
            isSame = isSame && merged[index] == expected[index];
        }

        CHECK(isSame);

        // 거꾸로 된 값으로 바꾼다. 같아지는 정점이 없어도 있어도 결과는 그 값이다.
        uint8 other[Count] = {};
        for (usize index = 0; index < Count; ++index) {
            other[index] = static_cast<uint8>(Count - 1 - index);
        }

        kept.weights = Span<const uint8>(other);
        REQUIRE(TerrainMerge::MergeWeights(blends, Span<const TerrainWeightMergeLayer>(replaced, 2),
                                           Count, merged));
        for (usize index = 0; index < Count; ++index) {
            isSame = isSame && merged[index] == other[index];
        }

        CHECK(isSame);
    }
}

// 8 bit로 반올림한 값을 다시 펴면 위 layer를 섞은 뒤 한 단계 어긋나는 정점이 있다: Replace가 앞의
// 16 bit를 남겨야 하는 까닭이다.
TEST(TerrainTools_WeightReplaceKeepsPrecision) {
    const TerrainPaintLayerBlend blend = MakeBlend(TerrainLayerBlendMethod::None);
    const Span<const TerrainPaintLayerBlend> blends(&blend, 1);
    constexpr usize Count = 256;
    uint8 values[Count] = {};
    for (usize index = 0; index < Count; ++index) {
        values[index] = static_cast<uint8>(index);
    }

    TerrainWeightMergePlane source;
    source.weights = Span<const uint8>(values);
    TerrainWeightMergeLayer first;
    first.planes = Span<const TerrainWeightMergePlane>(&source, 1);
    first.alpha = 0.3f;
    uint8 rounded[Count] = {};
    REQUIRE(TerrainMerge::MergeUnfinishedWeights(blends, {&first, 1}, Count, rounded));
    TerrainWeightMergePlane spread;
    spread.weights = Span<const uint8>(rounded);
    const TerrainWeightMergeLayer precise[] = {first, first};
    TerrainWeightMergeLayer coarse[] = {first, first};
    coarse[0].planes = Span<const TerrainWeightMergePlane>(&spread, 1);
    coarse[0].alpha = 1.0f;
    uint8 expected[Count] = {};
    uint8 merged[Count] = {};
    REQUIRE(TerrainMerge::MergeWeights(blends, Span<const TerrainWeightMergeLayer>(precise), Count,
                                       expected));
    REQUIRE(TerrainMerge::MergeWeights(blends, Span<const TerrainWeightMergeLayer>(coarse), Count,
                                       merged));
    usize different = 0;
    for (usize index = 0; index < Count; ++index) {
        different += expected[index] != merged[index] ? 1 : 0;
    }

    CHECK(different > 0);
}

// 바꾸는 칠 layer는 Premultiplied 묶음에서 빠진다: 묶음의 다른 칠 layer가 줄지 않는다.
TEST(TerrainTools_WeightReplaceLeavesGroup) {
    const TerrainPaintLayerBlend blends[2] = {
        MakeBlend(TerrainLayerBlendMethod::PremultipliedAlphaBlending, GroundGroup),
        MakeBlend(TerrainLayerBlendMethod::PremultipliedAlphaBlending, GroundGroup)};
    const uint8 baseWeights[2][1] = {{153}, {102}};
    const uint8 replaced[1] = {240};
    TerrainWeightMergePlane base[2];
    base[0].weights = Span<const uint8>(baseWeights[0]);
    base[1].weights = Span<const uint8>(baseWeights[1]);
    TerrainWeightMergePlane top[2];
    top[0].weights = Span<const uint8>(replaced);
    top[0].blendMode = TerrainWeightBlendMode::Replace;
    top[1].blendMode = TerrainWeightBlendMode::Excluded;
    TerrainWeightMergeLayer layers[2];
    layers[0].planes = Span<const TerrainWeightMergePlane>(base);
    layers[1].planes = Span<const TerrainWeightMergePlane>(top);
    uint8 out[2] = {};
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 240 && out[1] == 102);
    // 둘째를 더하기로 섞어도 첫째의 240은 묶음의 합에 들지 않는다.
    const uint8 more[1] = {0};
    top[1].weights = Span<const uint8>(more);
    top[1].blendMode = TerrainWeightBlendMode::Additive;
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 240 && out[1] == 102);
}

// 묶음 안 특이 섞기(둘째 단계 — UE usf:231–312). 앞 값 A 0.6·B 0.4(표준 layer). 절차 layer가
// 두 칠 layer를 AlphaBlend로 다루고 A는 표지 AlphaBlend·alpha 1·weight 1, B는 weight 0·표지
// Additive다. S = 0이므로 A = lerp(0.6, 1, 1) = 1, B = 0.4 · (1 − 0) + 0 = 0.4, 합 1.4로 나눠
// A = 0.714…(16 bit 46811 → byte 182), B = 0.285…(18724 → byte 73)이다.
TEST(TerrainTools_WeightPremultipliedNonAdditiveStep) {
    const TerrainPaintLayerBlend blends[2] = {
        MakeBlend(TerrainLayerBlendMethod::PremultipliedAlphaBlending, GroundGroup),
        MakeBlend(TerrainLayerBlendMethod::PremultipliedAlphaBlending, GroundGroup)};
    const uint8 baseA[1] = {153};
    const uint8 baseB[1] = {102};
    TerrainWeightMergePlane basePlanes[2];
    basePlanes[0].weights = Span<const uint8>(baseA);
    basePlanes[1].weights = Span<const uint8>(baseB);
    const uint8 topA[1] = {255};
    const uint8 topB[1] = {0};
    const uint16 topAlphaA[1] = {TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagAlphaBlend)};
    TerrainWeightMergePlane topPlanes[2];
    topPlanes[0].weights = Span<const uint8>(topA);
    topPlanes[0].alpha = Span<const uint16>(topAlphaA);
    topPlanes[0].blendMode = TerrainWeightBlendMode::AlphaBlend;
    topPlanes[1].weights = Span<const uint8>(topB);
    topPlanes[1].blendMode = TerrainWeightBlendMode::AlphaBlend;
    TerrainWeightMergeLayer layers[2];
    layers[0].planes = Span<const TerrainWeightMergePlane>(basePlanes);
    layers[1].planes = Span<const TerrainWeightMergePlane>(topPlanes);
    uint8 out[2] = {};
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 182 && out[1] == 73);
    uint8 reference[2] = {};
    ReferenceMergeVertex(Span<const TerrainPaintLayerBlend>(blends),
                         Span<const TerrainWeightMergeLayer>(layers), 0, reference);
    CHECK(reference[0] == 182 && reference[1] == 73);
}

// 구멍 layer는 edit layer alpha·Subtractive와 상관없이 Additive·alpha 1이고, weight alpha 0인
// edit layer에서도 섞인다.
TEST(TerrainTools_WeightHoleLayer) {
    const TerrainPaintLayerBlend blends[2] = {
        MakeBlend(TerrainLayerBlendMethod::None),
        MakeBlend(TerrainLayerBlendMethod::None, NoGroup, true)};
    const uint8 value[1] = {200};
    TerrainWeightMergePlane planes[2];
    planes[0].weights = Span<const uint8>(value);
    planes[1].weights = Span<const uint8>(value);
    planes[1].blendMode = TerrainWeightBlendMode::Subtractive;
    TerrainWeightMergeLayer layers[1];
    layers[0].planes = Span<const TerrainWeightMergePlane>(planes);
    layers[0].alpha = 0.25f;
    uint8 out[2] = {};
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 50 && out[1] == 200);

    layers[0].alpha = 0.0f;
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 0 && out[1] == 200);
}

// AlphaBlend 표지(lerp·min·max·더하기)와 alpha 평면.
TEST(TerrainTools_WeightAlphaBlendFlags) {
    const TerrainPaintLayerBlend blends[1] = {MakeBlend(TerrainLayerBlendMethod::None)};
    const uint8 base[1] = {200};
    const uint8 top[1] = {100};
    TerrainWeightMergePlane basePlane[1];
    basePlane[0].weights = Span<const uint8>(base);
    uint16 alpha[1] = {};
    TerrainWeightMergePlane topPlane[1];
    topPlane[0].weights = Span<const uint8>(top);
    topPlane[0].alpha = Span<const uint16>(alpha);
    topPlane[0].blendMode = TerrainWeightBlendMode::AlphaBlend;
    TerrainWeightMergeLayer layers[2];
    layers[0].planes = Span<const TerrainWeightMergePlane>(basePlane);
    layers[1].planes = Span<const TerrainWeightMergePlane>(topPlane);
    uint8 out[1] = {};

    alpha[0] = TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagAlphaBlend);
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 100);
    alpha[0] = TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagMin);
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 100);
    alpha[0] = TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagMax);
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 200);
    alpha[0] = TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagAdditive);
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 255);
    alpha[0] = TerrainAlphaCodec::Pack(0.0f, TerrainAlphaCodec::FlagAlphaBlend);
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 200);
}

// 무작위 칠 layer(섞기 방식·묶음·구멍)와 edit layer(방식·alpha 평면·alpha·보임)를 UE 식 참조
// 계산과 정점마다 비교한다. 둘째 단계(묶음 안 특이 섞기)도 지난다. 정점 수는 병합의 정점
// 덩이(256개) 셋에 걸치고 마지막 덩이가 덜 차게 잡는다(덩이 경계·평면 위치).
void CheckWeightsMatchReference(ReferenceWeightOutput kind) noexcept {
    constexpr usize VertexCount = 600;
    constexpr usize PaintCount = 6;
    constexpr usize LayerCount = 4;
    constexpr int32 Trials = 300;
    constexpr uint64 Groups[] = {NoGroup, GroundGroup, DetailGroup};
    constexpr usize GroupCount = sizeof(Groups) / sizeof(Groups[0]);
    const float alphas[] = {0.0f, 1.0f, 0.5f, 0.3f, 0.75f};
    SystemAllocator allocator;
    WeightTestRandom random;
    Array<uint8> weightPlanes(allocator);
    Array<uint16> alphaPlanes(allocator);
    Array<uint8> output(allocator);
    REQUIRE(weightPlanes.TryResize(LayerCount * PaintCount * VertexCount));
    REQUIRE(alphaPlanes.TryResize(LayerCount * PaintCount * VertexCount));
    REQUIRE(output.TryResize(PaintCount * VertexCount));
    for (int32 trial = 0; trial < Trials; ++trial) {
        TerrainPaintLayerBlend blends[PaintCount];
        for (usize paint = 0; paint < PaintCount; ++paint) {
            const auto method = static_cast<TerrainLayerBlendMethod>(random.Next() % 3);
            blends[paint] =
                MakeBlend(method, Groups[random.Next() % GroupCount], (random.Next() % 8) == 0);
        }

        TerrainWeightMergePlane planes[LayerCount][PaintCount];
        TerrainWeightMergeLayer layers[LayerCount];
        for (usize layer = 0; layer < LayerCount; ++layer) {
            for (usize paint = 0; paint < PaintCount; ++paint) {
                const usize offset = (layer * PaintCount + paint) * VertexCount;
                TerrainWeightMergePlane& plane = planes[layer][paint];
                plane.blendMode = static_cast<TerrainWeightBlendMode>(random.Next() % 4);
                const uint32 presence = random.Next() % 4;
                if (presence == 0) {
                    continue;
                }

                for (usize vertex = 0; vertex < VertexCount; ++vertex) {
                    weightPlanes[offset + vertex] = static_cast<uint8>(random.Next());
                    alphaPlanes[offset + vertex] = static_cast<uint16>(random.Next());
                }

                plane.weights = Span<const uint8>(weightPlanes.Data() + offset, VertexCount);
                if (presence >= 2) {
                    plane.alpha = Span<const uint16>(alphaPlanes.Data() + offset, VertexCount);
                }
            }

            layers[layer].planes = Span<const TerrainWeightMergePlane>(planes[layer]);
            layers[layer].alpha = alphas[random.Next() % 5];
            layers[layer].visible = (random.Next() % 6) != 0;
        }

        const Span<const TerrainPaintLayerBlend> blendView(blends);
        const Span<const TerrainWeightMergeLayer> layerView(layers);
        REQUIRE(kind == ReferenceWeightOutput::Packed
                    ? TerrainMerge::MergeWeights(blendView, layerView, VertexCount, output.View())
                    : TerrainMerge::MergeIntermediateWeights(blendView, layerView, VertexCount,
                                                             output.View()));
        for (usize vertex = 0; vertex < VertexCount; ++vertex) {
            uint8 expected[PaintCount] = {};
            ReferenceMergeVertex(blendView, layerView, vertex, expected, kind);
            for (usize paint = 0; paint < PaintCount; ++paint) {
                if (output[paint * VertexCount + vertex] != expected[paint]) {
                    CHECK(output[paint * VertexCount + vertex] == expected[paint]);
                    return;
                }
            }
        }
    }
}

TEST(TerrainTools_WeightsMatchReference) {
    CheckWeightsMatchReference(ReferenceWeightOutput::Packed);
}

// 중간 병합(Collapse — 5.5절 TN2d2b2)은 UE 선택 렌더와 같다: 최종 정규화까지 한 16 bit 값을
// 반올림 대신 내림으로 8 bit에 쓴다.
TEST(TerrainTools_IntermediateWeightsMatchReference) {
    CheckWeightsMatchReference(ReferenceWeightOutput::Blit);

    // grass·rock은 FinalWeightBlending, sand는 섞기 없음이다.
    const TerrainPaintLayerBlend blends[3] = {
        MakeBlend(TerrainLayerBlendMethod::FinalWeightBlending),
        MakeBlend(TerrainLayerBlendMethod::FinalWeightBlending),
        MakeBlend(TerrainLayerBlendMethod::None)};
    const uint8 grass[1] = {200};
    const uint8 rock[1] = {50};
    const uint8 sand[1] = {100};
    TerrainWeightMergePlane planes[3];
    planes[0].weights = Span<const uint8>(grass);
    planes[1].weights = Span<const uint8>(rock);
    planes[2].weights = Span<const uint8>(sand);
    TerrainWeightMergeLayer layers[1];
    layers[0].planes = Span<const TerrainWeightMergePlane>(planes);
    // edit layer 병합: grass 200 · 257 · 0.316 → 16242, rock 50 → 4061, sand 100 → 8121.
    layers[0].alpha = 0.316f;
    uint8 out[3] = {};
    REQUIRE(TerrainMerge::MergeIntermediateWeights(Span<const TerrainPaintLayerBlend>(blends),
                                                   Span<const TerrainWeightMergeLayer>(layers), 1,
                                                   Span<uint8>(out)));
    // 정규화: grass·rock을 합으로 나눠 52427·13108 → 내림 203·51(정규화 없으면 63·15). sand는
    // 정규화하지 않아 8121 → 내림 31.
    CHECK(out[0] == 203);
    CHECK(out[1] == 51);
    CHECK(out[2] == 31);
    // 최종 쓰기는 같은 16 bit 값의 반올림이다.
    REQUIRE(MergeSingleVertex(blends, layers, out));
    CHECK(out[0] == 204);
    CHECK(out[1] == 51);
    CHECK(out[2] == 32);
    // 정규화하지 않은 값도 반올림이다(5.3절, 15.9절).
    REQUIRE(TerrainMerge::MergeUnfinishedWeights(Span<const TerrainPaintLayerBlend>(blends),
                                                 Span<const TerrainWeightMergeLayer>(layers), 1,
                                                 Span<uint8>(out)));
    CHECK(out[0] == 63);
    CHECK(out[1] == 16);
    CHECK(out[2] == 32);
}

TEST(TerrainTools_WeightsRejectInvalidArguments) {
    const TerrainPaintLayerBlend blends[2] = {MakeBlend(TerrainLayerBlendMethod::None),
                                              MakeBlend(TerrainLayerBlendMethod::None)};
    const uint8 weights[3] = {1, 2, 3};
    const uint16 alpha[3] = {0xFFFC, 0xFFFC, 0xFFFC};
    uint8 out[6] = {9, 9, 9, 9, 9, 9};

    const auto expectRejected = [&](const TerrainWeightMergePlane(&planes)[2], float layerAlpha,
                                    usize outputCount) {
        TerrainWeightMergeLayer layer;
        layer.planes = Span<const TerrainWeightMergePlane>(planes);
        layer.alpha = layerAlpha;
        auto merged = TerrainMerge::MergeWeights(Span<const TerrainPaintLayerBlend>(blends),
                                                 Span<const TerrainWeightMergeLayer>(&layer, 1), 3,
                                                 Span<uint8>(out, outputCount));
        CHECK(!merged && merged.Error() == ErrorCode::InvalidArgument);
        for (const uint8 value : out) {
            CHECK(value == 9);
        }
    };

    TerrainWeightMergePlane good[2];
    good[0].weights = Span<const uint8>(weights);
    expectRejected(good, 1.0f, 5);                                      // 출력 길이
    expectRejected(good, platform::PlatformMath::Infinity<float>(), 6); // alpha 무한
    expectRejected(good, platform::PlatformMath::QuietNaN<float>(), 6); // alpha NaN
    expectRejected(good, 1.5f, 6);                                      // alpha 1 초과
    expectRejected(good, -0.25f, 6);                                    // alpha 음수

    // 평면이 출력과 겹침(제자리 병합).
    TerrainWeightMergePlane inPlace[2];
    inPlace[0].weights = Span<const uint8>(out + 3, 3);
    expectRejected(inPlace, 1.0f, 6);

    TerrainWeightMergePlane shortPlane[2];
    shortPlane[0].weights = Span<const uint8>(weights, 2);
    expectRejected(shortPlane, 1.0f, 6);

    TerrainWeightMergePlane alphaOnly[2];
    alphaOnly[1].alpha = Span<const uint16>(alpha);
    expectRejected(alphaOnly, 1.0f, 6);

    TerrainWeightMergePlane shortAlpha[2];
    shortAlpha[0].weights = Span<const uint8>(weights);
    shortAlpha[0].alpha = Span<const uint16>(alpha, 1);
    expectRejected(shortAlpha, 1.0f, 6);

    TerrainWeightMergePlane badMode[2];
    badMode[0].blendMode = static_cast<TerrainWeightBlendMode>(6);
    expectRejected(badMode, 1.0f, 6);

    // 바꾸기는 weights가 있고 alpha가 없어야 한다.
    TerrainWeightMergePlane replace[2];
    replace[0].blendMode = TerrainWeightBlendMode::Replace;
    expectRejected(replace, 1.0f, 6);
    replace[0].weights = Span<const uint8>(weights);
    replace[0].alpha = Span<const uint16>(alpha);
    expectRejected(replace, 1.0f, 6);

    // planes 수가 칠 layer 수와 다름.
    TerrainWeightMergeLayer oneOfTwo;
    oneOfTwo.planes = Span<const TerrainWeightMergePlane>(good, 1);
    auto mismatch = TerrainMerge::MergeWeights(Span<const TerrainPaintLayerBlend>(blends),
                                               Span<const TerrainWeightMergeLayer>(&oneOfTwo, 1), 3,
                                               Span<uint8>(out));
    CHECK(!mismatch && mismatch.Error() == ErrorCode::InvalidArgument);

    // 알 수 없는 칠 layer 섞기 방식.
    TerrainPaintLayerBlend badBlends[2] = {MakeBlend(TerrainLayerBlendMethod::None),
                                           MakeBlend(TerrainLayerBlendMethod::None)};
    badBlends[1].blendMethod = static_cast<TerrainLayerBlendMethod>(5);
    TerrainWeightMergeLayer goodLayer;
    goodLayer.planes = Span<const TerrainWeightMergePlane>(good);
    auto badMethod = TerrainMerge::MergeWeights(Span<const TerrainPaintLayerBlend>(badBlends),
                                                Span<const TerrainWeightMergeLayer>(&goodLayer, 1),
                                                3, Span<uint8>(out));
    CHECK(!badMethod && badMethod.Error() == ErrorCode::InvalidArgument);

    // 칠 layer 수 × vertexCount가 넘친다.
    auto overflow = TerrainMerge::MergeWeights(Span<const TerrainPaintLayerBlend>(blends),
                                               Span<const TerrainWeightMergeLayer>(),
                                               NumericLimits<usize>::Max(), Span<uint8>());
    CHECK(!overflow && overflow.Error() == ErrorCode::InvalidArgument);
    for (const uint8 value : out) {
        CHECK(value == 9);
    }

    // 보이지 않는 layer는 평면도 alpha도 보지 않는다.
    oneOfTwo.visible = false;
    oneOfTwo.alpha = platform::PlatformMath::QuietNaN<float>();
    CHECK(TerrainMerge::MergeWeights(Span<const TerrainPaintLayerBlend>(blends),
                                     Span<const TerrainWeightMergeLayer>(&oneOfTwo, 1), 3,
                                     Span<uint8>(out)));

    // 정점이 없으면 할 일이 없다(빈 평면은 길이 0과 맞는다).
    TerrainWeightMergePlane emptyPlanes[2];
    TerrainWeightMergeLayer emptyLayer;
    emptyLayer.planes = Span<const TerrainWeightMergePlane>(emptyPlanes);
    CHECK(TerrainMerge::MergeWeights(Span<const TerrainPaintLayerBlend>(blends),
                                     Span<const TerrainWeightMergeLayer>(&emptyLayer, 1), 0,
                                     Span<uint8>()));
}

} // namespace rocks::test::terrain_merge_weight_tests_file
