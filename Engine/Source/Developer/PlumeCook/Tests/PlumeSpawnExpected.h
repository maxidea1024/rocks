#pragma once

#include "PlumeColorExpected.h"
#include "PlumeConeExpected.h"
#include "PlumeDistanceExpected.h"
#include "PlumeRotationExpected.h"

#include <Core/Text/StringBuilder.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeScriptRole.h>

// 입자 생성 모듈 기대 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.20-UpdateForceModules.ko.md "PU4f3e 사슬 golden" bench): Initialize Particle 1.0
// (06.12.17절)·Add Velocity 1.2(06.12.16절) 모듈 시험과 사슬 시험이 함께 쓴다.
namespace rocks::plume_cook_test {

// ---- Initialize Particle ----

// 모드 값이다(라이브러리 enum 차례 — PlumeLibraryEnums.h).
inline constexpr int32 IpLifetimeDirect = 0;
inline constexpr int32 IpLifetimeRandom = 1;
inline constexpr int32 IpUnset = 0;
inline constexpr int32 IpDirect = 1;
inline constexpr int32 IpColorRange = 2;
inline constexpr int32 IpColorHsv = 3;
inline constexpr int32 IpChannelRgba = 0;
inline constexpr int32 IpChannelRgbA = 1;
inline constexpr int32 IpChannelIndividual = 2;
inline constexpr int32 IpMassRandom = 2;
inline constexpr int32 IpSizeUniform = 1;
inline constexpr int32 IpSizeRandomUniform = 2;
inline constexpr int32 IpSizeNonUniform = 3;
inline constexpr int32 IpSizeRandomNonUniform = 4;
inline constexpr int32 IpUvRandomX = 1;
inline constexpr int32 IpUvRandomY = 2;
inline constexpr int32 IpUvRandomXY = 3;
inline constexpr int32 IpUvCustom = 4;
inline constexpr int32 IpRotationRandom = 1;
inline constexpr int32 IpRotationDirect = 2;
inline constexpr int32 IpRotationNormalized = 3;
inline constexpr int32 IpPositionSimulation = 2;
inline constexpr int32 IpMeshRandom = 2;
// PlumeRandomnessMode Deterministic 값이다.
inline constexpr int32 IpDeterministic = 1;
// 무작위 묶음(모듈 static `<묶음> Randomness Mode`)이다.
inline constexpr usize IpLifetimeGroup = 0;
inline constexpr usize IpColorGroup = 1;
inline constexpr usize IpMassGroup = 2;
inline constexpr usize IpSizeGroup = 3;
inline constexpr usize IpUvGroup = 4;
inline constexpr usize IpRotationGroup = 5;
inline constexpr usize IpMeshScaleGroup = 6;
inline constexpr usize IpRandomGroups = 7;
inline constexpr usize IpPair = 2;

// 소유자 위치다(월드 공간 이미터의 Engine.Owner.Position — Simulation Position).
inline constexpr VmVec3 IpOwnerPosition{{100.0f, -200.0f, 300.0f}};
// 이미터 묶음 seed G(Emitter.RandomSeed)다.
inline constexpr int32 IpEmitterSeed = 13579;
// 이미터 생성 단계가 쓰는 Emitter.DistanceTraveled다(Particles.RibbonUVDistance binding).
inline constexpr StringView IpDistanceName = "Emitter.DistanceTraveled";
inline constexpr float IpDistanceTraveled = 42.5f;
// 그래프 리터럴이다(Direct Normalized Angle 배율·UV 뒤집기·Unset 질량).
inline constexpr float IpFullTurn = 360.0f;
inline constexpr float IpFlipped = -1.0f;
inline constexpr float IpKept = 1.0f;
inline constexpr float IpUnitMass = 1.0f;

// 호출 앞에 써 두는 속성 값이다(Unset 단계는 이 값이 남는다).
inline constexpr float IpPriorLifetime = 7.0f;
inline constexpr ColorValue IpPriorColor{{0.1f, 0.2f, 0.3f, 0.4f}};
inline constexpr float IpPriorMass = 3.0f;
inline constexpr float IpPriorSize[IpPair] = {2.0f, 3.0f};
inline constexpr float IpPriorUv[IpPair] = {0.5f, 0.25f};
inline constexpr float IpPriorRotation = 11.0f;
inline constexpr VmVec3 IpPriorScale{{4.0f, 5.0f, 6.0f}};
inline constexpr VmVec3 IpPriorPosition{{1.0f, 2.0f, 3.0f}};
inline constexpr int32 IpPriorMeshIndex = 9;
inline constexpr float IpPriorWidth = 13.0f;
inline constexpr float IpPriorTwist = 14.0f;
inline constexpr VmVec3 IpPriorFacing{{0.0f, 1.0f, 0.0f}};
inline constexpr float IpPriorMaterialRandom = 0.75f;

// 한 경우의 static·모듈 입력이다. 기본값은 UE static 기본값과 모듈 핀 기본값(06.12.17절
// 테이블)이고, 기본값과 다른 모듈 입력만 호출 앞에서 쓴다.
struct IpCase {
    bool storeStatics = true;
    bool writeMaterialRandom = true;
    int32 lifetimeMode = IpLifetimeDirect;
    int32 colorMode = IpDirect;
    int32 channelMode = IpChannelRgbA;
    bool adjustHue = true;
    bool adjustSaturation = false;
    bool adjustValue = false;
    bool adjustAlpha = false;
    int32 massMode = IpUnset;
    int32 sizeMode = IpUnset;
    int32 uvMode = IpUnset;
    int32 rotationMode = IpUnset;
    int32 meshScaleMode = IpUnset;
    int32 positionMode = IpPositionSimulation;
    bool usePositionOffset = false;
    int32 meshVisibilityMode = IpUnset;
    bool wrapIndex = true;
    int32 widthMode = IpUnset;
    int32 twistMode = IpUnset;
    int32 facingMode = IpUnset;
    int32 randomness[IpRandomGroups] = {};
    // 이미터 결정성·로컬 공간 마커다.
    bool determinism = true;
    bool localSpace = false;

    float lifetime = 1.0f;
    float lifetimeRange[IpPair] = {1.0f, 2.0f};
    ColorValue color{{1.0f, 1.0f, 1.0f, 1.0f}};
    ColorValue colorMin{{0.0f, 0.0f, 0.0f, 1.0f}};
    ColorValue colorMax{{1.0f, 1.0f, 1.0f, 1.0f}};
    float hueRange[IpPair] = {-0.1f, 0.1f};
    float saturationRange[IpPair] = {0.8f, 1.0f};
    float valueRange[IpPair] = {0.8f, 1.0f};
    float alphaRange[IpPair] = {0.8f, 1.0f};
    float mass = 1.0f;
    float massRange[IpPair] = {0.75f, 1.25f};
    float spriteSize[IpPair] = {10.0f, 10.0f};
    float spriteSizeMin[IpPair] = {5.0f, 5.0f};
    float spriteSizeMax[IpPair] = {10.0f, 10.0f};
    float uniformSize = 10.0f;
    float uniformSizeRange[IpPair] = {5.0f, 10.0f};
    float uvScale[IpPair] = {1.0f, 1.0f};
    float rotation = 0.0f;
    float rotationRange[IpPair] = {0.0f, 360.0f};
    VmVec3 meshScale{{1.0f, 1.0f, 1.0f}};
    VmVec3 meshScaleMin{{1.0f, 1.0f, 1.0f}};
    VmVec3 meshScaleMax{{2.0f, 2.0f, 2.0f}};
    float meshUniform = 1.0f;
    float meshUniformRange[IpPair] = {1.0f, 2.0f};
    VmVec3 position;
    VmVec3 offset;
    int32 offsetSpace = RotSimulation;
    int32 meshIndex = 0;
    // Mesh Renderer Info 포트가 가리키는 메시 렌더러의 원소 수 N이다(0 = 빈 참조 — 09.14.8절). Wrap
    // 참·Random 분기의 기대값만 쓴다.
    int32 meshCount = 0;
    float width = 5.0f;
    float twist = 0.0f;
    VmVec3 facing{{0.0f, 0.0f, 1.0f}};
    // Material Random 모듈 입력을 호출 앞에서 쓴다(기본값 그래프를 컴파일하지 않음).
    bool overrideMaterialRandom = false;
    float materialRandom = 0.0f;
    // 앞 모듈이 Particles.RibbonUVDistance를 쓴다(binding보다 먼저).
    bool writeRibbonDistance = false;
    float ribbonDistance = 0.0f;
};

struct IpExpected {
    float lifetime = IpPriorLifetime;
    ColorValue color = IpPriorColor;
    float mass = IpPriorMass;
    float size[IpPair] = {IpPriorSize[0], IpPriorSize[1]};
    float uv[IpPair] = {IpPriorUv[0], IpPriorUv[1]};
    float rotation = IpPriorRotation;
    VmVec3 scale = IpPriorScale;
    VmVec3 position = IpPriorPosition;
    int32 meshIndex = IpPriorMeshIndex;
    float ribbonDistance = IpDistanceTraveled;
    float width = IpPriorWidth;
    float twist = IpPriorTwist;
    VmVec3 facing = IpPriorFacing;
    float materialRandom = IpPriorMaterialRandom;
};

// 엔진 값이다: 회전 시험 값(Transform Vector 행렬)에 소유자 위치와 묶음 seed를 더한다.
inline uint32 IpValues(PlumeUniformSourceKind kind, StringView name, uint32 component) noexcept {
    if (kind == PlumeUniformSourceKind::Engine) {
        if (name == "Emitter.RandomSeed" && component == 0) {
            return static_cast<uint32>(IpEmitterSeed);
        }

        if (name == "Engine.Owner.Position" && component < VmVector3) {
            return plume_compiler_test::FloatBits(IpOwnerPosition.v[component]);
        }
    }

    return RotValues(kind, name, component);
}

// seed 난수 호출 번호를 차례로 나눠 주는 행 하나의 기대값 계산이다(Fixed·Override 거짓: s1 =
// UniqueID(첫 생성이라 행 번호), s2 = Translator.CallID(읽기 차례 = 호출 번호 − 1), s3 = G).
// groupIn은 G(Emitter.RandomSeed — 시험 값 함수가 주는 값)다. 같은 단계의 다음 모듈은 counter를
// 이어 받는다(06.12.20절 "seed 경로").
struct IpRandom {
    explicit IpRandom(usize rowIn, int32 groupIn = IpEmitterSeed) noexcept
        : row(rowIn), group(groupIn) {
    }

    RandomSeeds Next() noexcept {
        ++counter;
        RandomSeeds seeds;
        seeds.s1 = static_cast<int32>(row);
        seeds.s2 = RandomCallId(plume_compiler_test::SystemEmitterA, PlumeScriptRole::ParticleSpawn,
                                static_cast<uint32>(counter - 1));
        seeds.s3 = group;
        seeds.counter = counter;
        return seeds;
    }

    float Float(float min, float max) noexcept {
        return RandomExpectedFloat(Next(), min, max);
    }

    float Float(const float (&range)[IpPair]) noexcept {
        return Float(range[0], range[1]);
    }

    // Calculate Random Range(성분 count개 — 폭 3 이하는 rand3, 4는 rand4): Min + r × (Max − Min).
    void Range(const float* min, const float* max, usize count, float* out) noexcept {
        const RandomSeeds seeds = Next();
        float lanes[RandomLanes] = {};
        RandomReference(seeds.s1, seeds.s2, seeds.s3, seeds.counter, count, lanes);
        for (usize index = 0; index < count; ++index) {
            const float width = max[index] - min[index];
            const float product = lanes[index] * width;
            out[index] = min[index] + product;
        }
    }

    // Calculate Random Bool(안쪽 Integer(0, 1) > 0)을 고른 If 값이다: 참 −1, 거짓 1.
    float Flip() noexcept {
        const RandomSeeds seeds = Next();
        float lanes[RandomLanes] = {};
        RandomReference(seeds.s1, seeds.s2, seeds.s3, seeds.counter, 1, lanes);
        const float product = lanes[0] * 2.0f;
        return static_cast<int32>(product) > 0 ? IpFlipped : IpKept;
    }

    usize row;
    int32 group;
    int32 counter = 0;
};

// VM lerp다: b × c + a × (1 − c).
inline float IpLerp(float a, float b, float c) noexcept {
    const float right = b * c;
    const float left = a * (1.0f - c);
    return right + left;
}

inline VmVec3 IpTransformed(const IpCase& test) noexcept {
    const RotVec moved =
        RotToSimulation(RotVec{{test.offset.v[0], test.offset.v[1], test.offset.v[2]}},
                        test.offsetSpace, test.localSpace);
    return VmVec3{{moved.v[0], moved.v[1], moved.v[2]}};
}

inline void IpColorOf(const IpCase& test, IpRandom& random, FunctionProbes& probes,
                      IpExpected& out) noexcept {
    if (test.colorMode == IpDirect) {
        out.color = test.color;
        return;
    }

    if (test.colorMode == IpColorRange) {
        if (test.channelMode == IpChannelIndividual) {
            random.Range(test.colorMin.v, test.colorMax.v, ColorChannels, out.color.v);
            return;
        }

        const float t = random.Float(0.0f, 1.0f);
        for (usize channel = 0; channel < ColorRgbChannels; ++channel) {
            out.color.v[channel] = IpLerp(test.colorMin.v[channel], test.colorMax.v[channel], t);
        }

        out.color.v[3] = test.channelMode == IpChannelRgba
                             ? IpLerp(test.colorMin.v[3], test.colorMax.v[3], t)
                             : random.Float(test.colorMin.v[3], test.colorMax.v[3]);
        return;
    }

    if (test.colorMode == IpColorHsv) {
        const float hue = test.adjustHue ? random.Float(test.hueRange) : 0.0f;
        const float saturation = test.adjustSaturation ? random.Float(test.saturationRange) : 1.0f;
        const float value = test.adjustValue ? random.Float(test.valueRange) : 1.0f;
        const float alpha = test.adjustAlpha ? random.Float(test.alphaRange) : 1.0f;
        out.color = HueShiftOf(test.color, hue, saturation, value, probes);
        out.color.v[3] = out.color.v[3] * alpha;
    }
}

inline void IpSizeOf(const IpCase& test, IpRandom& random, IpExpected& out) noexcept {
    if (test.sizeMode == IpSizeUniform) {
        out.size[0] = test.uniformSize;
        out.size[1] = test.uniformSize;
    } else if (test.sizeMode == IpSizeRandomUniform) {
        const float size = random.Float(test.uniformSizeRange);
        out.size[0] = size;
        out.size[1] = size;
    } else if (test.sizeMode == IpSizeNonUniform) {
        out.size[0] = test.spriteSize[0];
        out.size[1] = test.spriteSize[1];
    } else if (test.sizeMode == IpSizeRandomNonUniform) {
        random.Range(test.spriteSizeMin, test.spriteSizeMax, IpPair, out.size);
    }
}

inline void IpUvOf(const IpCase& test, IpRandom& random, IpExpected& out) noexcept {
    if (test.uvMode == IpUvRandomX) {
        out.uv[0] = random.Flip();
        out.uv[1] = IpKept;
    } else if (test.uvMode == IpUvRandomY) {
        out.uv[0] = IpKept;
        out.uv[1] = random.Flip();
    } else if (test.uvMode == IpUvRandomXY) {
        out.uv[0] = random.Flip();
        out.uv[1] = random.Flip();
    } else if (test.uvMode == IpUvCustom) {
        out.uv[0] = test.uvScale[0];
        out.uv[1] = test.uvScale[1];
    }
}

inline void IpScaleOf(const IpCase& test, IpRandom& random, IpExpected& out) noexcept {
    if (test.meshScaleMode == IpSizeUniform) {
        out.scale = VmVec3{{test.meshUniform, test.meshUniform, test.meshUniform}};
    } else if (test.meshScaleMode == IpSizeRandomUniform) {
        const float scale = random.Float(test.meshUniformRange);
        out.scale = VmVec3{{scale, scale, scale}};
    } else if (test.meshScaleMode == IpSizeNonUniform) {
        out.scale = test.meshScale;
    } else if (test.meshScaleMode == IpSizeRandomNonUniform) {
        random.Range(test.meshScaleMin.v, test.meshScaleMax.v, VmVector3, out.scale.v);
    }
}

inline void IpPositionOf(const IpCase& test, IpExpected& out) noexcept {
    const VmVec3 moved = IpTransformed(test);
    if (test.positionMode == IpDirect) {
        out.position = test.position;
        if (test.usePositionOffset) {
            for (usize axis = 0; axis < VmVector3; ++axis) {
                out.position.v[axis] = test.position.v[axis] + moved.v[axis];
            }
        }

        return;
    }

    if (test.positionMode == IpPositionSimulation) {
        const VmVec3 simulation = test.localSpace ? VmVec3{} : IpOwnerPosition;
        for (usize axis = 0; axis < VmVector3; ++axis) {
            // 오프셋을 쓰지 않으면 Offset × 0을 더한다(UE 그래프 그대로).
            const float added = test.usePositionOffset ? moved.v[axis] : test.offset.v[axis] * 0.0f;
            out.position.v[axis] = simulation.v[axis] + added;
        }
    }
}

// 한 호출의 기대값이다. prior는 호출 앞 값(앞 쓰기 또는 앞 호출의 결과)이고, random은 단계 안
// 호출 번호를 이어 나눈다.
inline IpExpected IpExpectedOf(const IpCase& test, const IpExpected& prior, IpRandom& random,
                               FunctionProbes& probes) noexcept {
    IpExpected out = prior;
    // 1. Material Random: 입구가 기본값 그래프를 몸체보다 먼저 컴파일한다(쓰기 거짓이어도 번호를
    // 쓴다). 비결정 이미터면 그 호출(전파 없음 — Simulation Defaults)은 seed 번호를 쓰지 않는다.
    float materialRandom = test.materialRandom;
    if (!test.overrideMaterialRandom) {
        plume_compiler_test::Need(test.determinism || !test.writeMaterialRandom,
                                  "non-deterministic material random has no golden");
        materialRandom = test.determinism ? random.Float(0.0f, 1.0f) : 0.0f;
    }

    if (test.writeMaterialRandom) {
        out.materialRandom = materialRandom;
    }

    // 2. Lifetime(Unset 없음).
    out.lifetime =
        test.lifetimeMode == IpLifetimeRandom ? random.Float(test.lifetimeRange) : test.lifetime;
    // 3. Color.
    IpColorOf(test, random, probes, out);
    // 4. Mass(Unset은 1).
    if (test.massMode == IpUnset) {
        out.mass = IpUnitMass;
    } else if (test.massMode == IpDirect) {
        out.mass = test.mass;
    } else {
        out.mass = random.Float(test.massRange);
    }

    // 5–8. Sprite Size·UV·Rotation·Mesh Scale.
    IpSizeOf(test, random, out);
    IpUvOf(test, random, out);
    if (test.rotationMode == IpRotationRandom) {
        out.rotation = random.Float(test.rotationRange);
    } else if (test.rotationMode == IpRotationDirect) {
        out.rotation = test.rotation;
    } else if (test.rotationMode == IpRotationNormalized) {
        out.rotation = test.rotation * IpFullTurn;
    }

    IpScaleOf(test, random, out);
    // 9. Position.
    IpPositionOf(test, out);
    // 10. Mesh index(09.14.8절): Direct Set은 Wrap 거짓이면 그 번호, Wrap 참이면 정수
    // FMod(Abs(index), N) = a − N·(a / N)이고 divi(a, 0) = 0이라 N = 0이면 Abs(index)다. Random은
    // RandomRangeInteger(0, N − 1) = f2i(r × N)(결정 길 — 6.12.15절, 전파 없음이라 이미터 결정성을
    // 따른다)이고 N = 0이면 0이다. 비결정 이미터의 N > 0은 값이 정해지지 않아 부르는 쪽이 [0, N −
    // 1] 범위로 본다(여기서는 0).
    if (test.meshVisibilityMode == IpDirect) {
        if (!test.wrapIndex) {
            out.meshIndex = test.meshIndex;
        } else {
            const int32 magnitude = test.meshIndex < 0 ? -test.meshIndex : test.meshIndex;
            const int32 quotient = test.meshCount == 0 ? 0 : magnitude / test.meshCount;
            out.meshIndex = magnitude - test.meshCount * quotient;
        }
    } else if (test.meshVisibilityMode == IpMeshRandom) {
        out.meshIndex =
            test.determinism ? RandomExpectedInteger(random.Next(), 0, test.meshCount - 1) : 0;
    }

    // 11. Ribbon 거리(binding — 앞 쓰기가 있으면 그 값).
    out.ribbonDistance = test.writeRibbonDistance ? test.ribbonDistance : IpDistanceTraveled;
    // 12. Ribbon.
    if (test.widthMode == IpDirect) {
        out.width = test.width;
    }

    if (test.twistMode == IpDirect) {
        out.twist = test.twist;
    }

    if (test.facingMode == IpDirect) {
        out.facing = test.facing;
    }

    return out;
}

// Initialize Particle 호출 만들기다(모듈 시험과 사슬 시험).

inline bool IpSameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

inline bool IpSameBits(const float* left, const float* right, usize count) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (plume_compiler_test::FloatBits(left[index]) !=
            plume_compiler_test::FloatBits(right[index])) {
            return false;
        }
    }

    return true;
}

inline Array<uint8> IpBytes(const float* values, usize count) noexcept {
    Array<uint8> bytes = plume_compiler_test::FloatBytes({values[0]});
    for (usize index = 1; index < count; ++index) {
        const Array<uint8> next = plume_compiler_test::FloatBytes({values[index]});
        plume_compiler_test::Need(bytes.TryAppend(next.View()).IsOk(),
                                  "initialize particle bytes failed");
    }

    return bytes;
}

// alias.input에 value를 쓴다(기본값과 bit가 같으면 쓰지 않는다).
inline void IpWrite(BenchChain& chain, StringView alias, StringView input, StringView type,
                    const float* value, const float* base, usize count) noexcept {
    if (IpSameBits(value, base, count)) {
        return;
    }

    StringBuilder<> name(chain.doc.env.allocator);
    plume_compiler_test::Need(name.TryAppend(alias).IsOk() && name.TryAppend(".").IsOk() &&
                                  name.TryAppend(input).IsOk(),
                              "initialize particle name failed");
    chain.Write(name.View(), type, IpBytes(value, count));
}

inline void IpWriteInt(BenchChain& chain, StringView alias, StringView input, StringView type,
                       int32 value, int32 base) noexcept {
    if (value == base) {
        return;
    }

    StringBuilder<> name(chain.doc.env.allocator);
    plume_compiler_test::Need(name.TryAppend(alias).IsOk() && name.TryAppend(".").IsOk() &&
                                  name.TryAppend(input).IsOk(),
                              "initialize particle name failed");
    chain.Write(name.View(), type, plume_compiler_test::IntBytes({value}));
}

// 모듈 입력 override(별칭 이름 alias.<입력>)다.
inline void IpInputs(BenchChain& chain, StringView alias, const IpCase& test) noexcept {
    const IpCase base;
    IpWrite(chain, alias, "Lifetime", "float", &test.lifetime, &base.lifetime, 1);
    IpWrite(chain, alias, "Lifetime Min", "float", &test.lifetimeRange[0], &base.lifetimeRange[0],
            1);
    IpWrite(chain, alias, "Lifetime Max", "float", &test.lifetimeRange[1], &base.lifetimeRange[1],
            1);
    IpWrite(chain, alias, "Color", "color", test.color.v, base.color.v, ColorChannels);
    IpWrite(chain, alias, "Color Minimum", "color", test.colorMin.v, base.colorMin.v,
            ColorChannels);
    IpWrite(chain, alias, "Color Maximum", "color", test.colorMax.v, base.colorMax.v,
            ColorChannels);
    IpWrite(chain, alias, "Hue Shift Range", "vec2", test.hueRange, base.hueRange, IpPair);
    IpWrite(chain, alias, "Saturation Range", "vec2", test.saturationRange, base.saturationRange,
            IpPair);
    IpWrite(chain, alias, "Value Range", "vec2", test.valueRange, base.valueRange, IpPair);
    IpWrite(chain, alias, "Alpha Scale Range", "vec2", test.alphaRange, base.alphaRange, IpPair);
    IpWrite(chain, alias, "Mass", "float", &test.mass, &base.mass, 1);
    IpWrite(chain, alias, "Mass Min", "float", &test.massRange[0], &base.massRange[0], 1);
    IpWrite(chain, alias, "Mass Max", "float", &test.massRange[1], &base.massRange[1], 1);
    IpWrite(chain, alias, "Sprite Size", "vec2", test.spriteSize, base.spriteSize, IpPair);
    IpWrite(chain, alias, "Sprite Size Min", "vec2", test.spriteSizeMin, base.spriteSizeMin,
            IpPair);
    IpWrite(chain, alias, "Sprite Size Max", "vec2", test.spriteSizeMax, base.spriteSizeMax,
            IpPair);
    IpWrite(chain, alias, "Uniform Sprite Size", "float", &test.uniformSize, &base.uniformSize, 1);
    IpWrite(chain, alias, "Uniform Sprite Size Min", "float", &test.uniformSizeRange[0],
            &base.uniformSizeRange[0], 1);
    IpWrite(chain, alias, "Uniform Sprite Size Max", "float", &test.uniformSizeRange[1],
            &base.uniformSizeRange[1], 1);
    IpWrite(chain, alias, "Sprite UV Scale", "vec2", test.uvScale, base.uvScale, IpPair);
    IpWrite(chain, alias, "Sprite Rotation Angle", "float", &test.rotation, &base.rotation, 1);
    IpWrite(chain, alias, "Sprite Rotation Angle Min", "float", &test.rotationRange[0],
            &base.rotationRange[0], 1);
    IpWrite(chain, alias, "Sprite Rotation Angle Max", "float", &test.rotationRange[1],
            &base.rotationRange[1], 1);
    IpWrite(chain, alias, "Mesh Scale", "vec3", test.meshScale.v, base.meshScale.v, VmVector3);
    IpWrite(chain, alias, "Mesh Scale Min", "vec3", test.meshScaleMin.v, base.meshScaleMin.v,
            VmVector3);
    IpWrite(chain, alias, "Mesh Scale Max", "vec3", test.meshScaleMax.v, base.meshScaleMax.v,
            VmVector3);
    IpWrite(chain, alias, "Mesh Uniform Scale", "float", &test.meshUniform, &base.meshUniform, 1);
    IpWrite(chain, alias, "Mesh Uniform Scale Min", "float", &test.meshUniformRange[0],
            &base.meshUniformRange[0], 1);
    IpWrite(chain, alias, "Mesh Uniform Scale Max", "float", &test.meshUniformRange[1],
            &base.meshUniformRange[1], 1);
    IpWrite(chain, alias, "Position", "position", test.position.v, base.position.v, VmVector3);
    IpWrite(chain, alias, "Position Offset", "vec3", test.offset.v, base.offset.v, VmVector3);
    IpWriteInt(chain, alias, "Position Offset Coordinate Space", PlumeCoordinateSpaceTypeName,
               test.offsetSpace, base.offsetSpace);
    IpWriteInt(chain, alias, "Mesh Renderer Mesh Index", "int", test.meshIndex, base.meshIndex);
    IpWrite(chain, alias, "Ribbon Width", "float", &test.width, &base.width, 1);
    // 이름 끝 빈칸은 UE 그대로다.
    IpWrite(chain, alias, "Ribbon Twist ", "float", &test.twist, &base.twist, 1);
    IpWrite(chain, alias, "Ribbon Facing Vector", "vec3", test.facing.v, base.facing.v, VmVector3);
    if (test.overrideMaterialRandom) {
        IpWrite(chain, alias, "Material Random", "float", &test.materialRandom,
                &base.materialRandom, 1);
    }
}

// Initialize Particle 호출 노드다(static 핀 스물일곱 — storeStatics면 값을 저장한다).
inline Guid IpCall(BenchFunctionEmitter& function, StringView name, const IpCase& test) noexcept {
    const Guid call = function.Call(
        name, PlumeEngineScriptInitializeParticleId,
        {{"Source", "parameterMap"},
         {"Write Material Random", "bool", true},
         {"Lifetime Mode", PlumeLifetimeModeTypeName, true},
         {"Color Mode", PlumeColorInitializationModeTypeName, true},
         {"Color Channel Mode", PlumeChannelCorrelationTypeName, true},
         {"AdjustHue", "bool", true},
         {"AdjustSaturation", "bool", true},
         {"AdjustValue", "bool", true},
         {"AdjustAlpha", "bool", true},
         {"Mass Mode", PlumeMassInitializationModeTypeName, true},
         {"Sprite Size Mode", PlumeSizeScaleModeTypeName, true},
         {"Sprite UV Mode", PlumeUvFlippingModeTypeName, true},
         {"Sprite Rotation Mode", PlumeSpriteRotationModeTypeName, true},
         {"Mesh Scale Mode", PlumeSizeScaleModeTypeName, true},
         {"Position Mode", PlumePositionInitializationModeTypeName, true},
         {"UsePositionOffset", "bool", true},
         {"Mesh Renderer Array Visibility Mode", PlumeUnsetDirectSetRandomTypeName, true},
         {"Wrap Index By Mesh Count", "bool", true},
         {"Ribbon Width Mode", PlumeUnsetDirectSetTypeName, true},
         {"Ribbon Twist Mode", PlumeUnsetDirectSetTypeName, true},
         {"Ribbon Facing Mode", PlumeUnsetDirectSetTypeName, true},
         {"Lifetime Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Color Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Mass Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Sprite Size Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Sprite UV Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Sprite Rotation Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Mesh Scale Randomness Mode", PlumeRandomnessModeTypeName, true}},
        {{"Dest", "parameterMap"}});
    if (!test.storeStatics) {
        return call;
    }

    function.SetBool(call, "Write Material Random", test.writeMaterialRandom);
    function.SetInt(call, "Lifetime Mode", test.lifetimeMode);
    function.SetInt(call, "Color Mode", test.colorMode);
    function.SetInt(call, "Color Channel Mode", test.channelMode);
    function.SetBool(call, "AdjustHue", test.adjustHue);
    function.SetBool(call, "AdjustSaturation", test.adjustSaturation);
    function.SetBool(call, "AdjustValue", test.adjustValue);
    function.SetBool(call, "AdjustAlpha", test.adjustAlpha);
    function.SetInt(call, "Mass Mode", test.massMode);
    function.SetInt(call, "Sprite Size Mode", test.sizeMode);
    function.SetInt(call, "Sprite UV Mode", test.uvMode);
    function.SetInt(call, "Sprite Rotation Mode", test.rotationMode);
    function.SetInt(call, "Mesh Scale Mode", test.meshScaleMode);
    function.SetInt(call, "Position Mode", test.positionMode);
    function.SetBool(call, "UsePositionOffset", test.usePositionOffset);
    function.SetInt(call, "Mesh Renderer Array Visibility Mode", test.meshVisibilityMode);
    function.SetBool(call, "Wrap Index By Mesh Count", test.wrapIndex);
    function.SetInt(call, "Ribbon Width Mode", test.widthMode);
    function.SetInt(call, "Ribbon Twist Mode", test.twistMode);
    function.SetInt(call, "Ribbon Facing Mode", test.facingMode);
    constexpr StringView groups[IpRandomGroups] = {
        "Lifetime Randomness Mode",  "Color Randomness Mode",
        "Mass Randomness Mode",      "Sprite Size Randomness Mode",
        "Sprite UV Randomness Mode", "Sprite Rotation Randomness Mode",
        "Mesh Scale Randomness Mode"};
    for (usize group = 0; group < IpRandomGroups; ++group) {
        function.SetInt(call, groups[group], test.randomness[group]);
    }

    return call;
}

// ---- Add Velocity ----

// PlumeVelocityMode 값이다.
inline constexpr int32 AvLinear = 0;
inline constexpr int32 AvFromPoint = 1;
inline constexpr int32 AvInCone = 2;
// PlumeRandomnessMode Deterministic 값이다.
inline constexpr int32 AvDeterministic = 1;
inline constexpr StringView AvCallName = "AddVelocity";
// 소유자 위치다(월드 공간 이미터의 Engine.Emitter.SimulationPosition).
inline constexpr VmVec3 AvOwnerPosition{{100.0f, -200.0f, 300.0f}};
// 이미터 묶음 seed G(Emitter.RandomSeed)다.
inline constexpr int32 AvEmitterSeed = 24680;
// Radius Falloff Exponent 하한 1e−5의 bit다(그래프 리터럴).
inline constexpr uint32 AvExponentFloorBits = 0x3727C5ACu;
// In Cone의 Calculate Random Range Float 호출: Seed 핀 저장 값 −1, 호출 번호 1(원뿔 각 입력이라
// 원뿔 함수 안 호출 셋보다 먼저 낮춘다). 원뿔 함수 안 호출은 그다음 번호다.
inline constexpr int32 AvRandomRangeSeed = -1;
inline constexpr int32 AvRandomRangeCounter = 1;
inline constexpr int32 AvConeCounterBase = 1;
// From Point의 Calculate Random Unit Vector 호출 번호다(그 단계의 유일한 seed 난수).
inline constexpr int32 AvUnitCounter = 1;
// 무작위 단위 벡터 x·y의 허용 오차(속력 배율 앞)다.
inline constexpr float AvUnitTolerance = 1.0e-5f;
inline constexpr usize AvMatrixComponents = 16;
inline constexpr usize AvNearFarComponents = 2;
inline constexpr usize AvQuaternionComponents = 4;
inline constexpr StringView AvVelocityName = "Particles.Velocity";
inline constexpr StringView AvFalloffName = "Particles.AvFalloff";
inline constexpr StringView AvConeAxisName = "Particles.AvConeAxis";

// 한 경우의 static·모듈 입력이다. 기본값은 모듈 핀 기본값(06.12.16절 표)이고, 기본값과 다른
// 입력만 호출 앞에서 쓴다.
struct AvCase {
    int32 mode = AvLinear;
    int32 rotationMode = RotModeDefault;
    bool additional = false;
    int32 coneAngleMode = ConeDegrees;
    // Fixed Random Seed·Override Seed static이다(결정성 seed 셋 — AvSeeds).
    bool fixedSeed = false;
    bool overrideSeed = false;
    int32 randomnessMode = 0;
    // 이미터 결정성·로컬 공간 표지다.
    bool determinism = false;
    bool localSpace = false;

    VmVec3 velocity{{0.0f, 0.0f, 50.0f}};
    float speedScale = 1.0f;
    float speed = 25.0f;
    bool useFalloff = false;
    float constrain = 0.0f;
    bool invert = true;
    float nearFar[AvNearFarComponents] = {1.0f, 0.0f};
    float exponent = 1.0f;
    VmVec3 originOffset;
    int32 originSpace = RotLocal;
    // Velocity Origin·Default Position은 binding이다: override가 없으면 binding 값.
    bool overrideOrigin = false;
    VmVec3 origin;
    bool overrideDefaultPosition = false;
    VmVec3 defaultPosition;
    // 앞 모듈이 Particles.Position을 쓴다(Default Position binding이 읽는다).
    bool writePosition = false;
    VmVec3 position;

    VmVec3 coneAxis{{1.0f, 0.0f, 0.0f}};
    float coneAngle = 45.0f;
    float innerCone = 0.0f;
    bool useVelDistribution = false;
    float distribution = 0.5f;
    bool useConeFalloff = false;
    float speedFalloff = 0.7f;
    int32 seed = 0;

    int32 rotationSpace = RotLocal;
    VmVec3 yawPitchRoll;
    VmVec3 rotationAxis{{1.0f, 0.0f, 0.0f}};
    float rotationAngle = 0.0f;
    float quaternion[AvQuaternionComponents] = {0.0f, 0.0f, 0.0f, 1.0f};
    bool invertQuaternion = false;
    VmVec3 additionalYawPitchRoll;

    // 앞 모듈이 Particles.Velocity를 쓴다(Add Velocity는 그 값에 더한다).
    bool writePrior = false;
    VmVec3 prior;
};

struct AvExpected {
    VmVec3 velocity;
    float falloff = 0.0f;
    VmVec3 coneAxis;
    // From Point 두 위치가 같다(방향이 무작위 단위 벡터 fallback — 속력 speed).
    bool samePoint = false;
    float speed = 0.0f;
};

// 엔진 값이다: 회전 시험 값(System 축·크기 없는 두 행렬)에 Rotation Matrix binding이 읽는
// Engine.Owner.SystemLocalToWorld(회전 시험의 Rotation Matrix 입력 값), 소유자 위치, 묶음 seed를
// 더한다.
inline uint32 AvValues(PlumeUniformSourceKind kind, StringView name, uint32 component) noexcept {
    if (kind == PlumeUniformSourceKind::Engine) {
        if (name == "Emitter.RandomSeed" && component == 0) {
            return static_cast<uint32>(AvEmitterSeed);
        }

        if (name == "Engine.Owner.SystemLocalToWorld" && component < AvMatrixComponents) {
            return plume_compiler_test::FloatBits(RotFormulaMatrix(RotRotationMatrix).m[component]);
        }

        if (name == "Engine.Owner.Position" && component < VmVector3) {
            return plume_compiler_test::FloatBits(AvOwnerPosition.v[component]);
        }
    }

    return RotValues(kind, name, component);
}

// 입자 생성 단계 결정성 seed 셋이다(06.12.15절 r(X)): Fixed 참이면 s1 = (Override ? Seed : G),
// s2 = s3 = 0. 거짓이면 s1 = UniqueID(시험 묶음은 첫 생성이라 행 번호), s2 = Translator.CallID(읽기
// 차례 n = 호출 번호 − 1 — 모듈의 seed 난수 호출은 모두 Fixed가 같다), s3 = (Override ? Seed : G).
// seedPin은 그 호출의 Seed 입력 값이다.
inline RandomSeeds AvSeeds(const AvCase& test, int32 seedPin, usize row, int32 counter) noexcept {
    RandomSeeds seeds;
    seeds.counter = counter;
    const int32 chosen = test.overrideSeed ? seedPin : AvEmitterSeed;
    if (test.fixedSeed) {
        seeds.s1 = chosen;
        return seeds;
    }

    seeds.s1 = static_cast<int32>(row);
    seeds.s2 = RandomCallId(plume_compiler_test::SystemEmitterA, PlumeScriptRole::ParticleSpawn,
                            static_cast<uint32>(counter - 1));
    seeds.s3 = chosen;
    return seeds;
}

// VM lerp다: b × c + a × (1 − c).
inline float AvLerp(float a, float b, float c) noexcept {
    const float right = b * c;
    const float left = a * (1.0f - c);
    return right + left;
}

inline bool AvSameBits(const float* left, const float* right, usize count) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (plume_compiler_test::FloatBits(left[index]) !=
            plume_compiler_test::FloatBits(right[index])) {
            return false;
        }
    }

    return true;
}

inline RotVec AvRotVec(const VmVec3& value) noexcept {
    return RotVec{{value.v[0], value.v[1], value.v[2]}};
}

// Transform Stack Rotation의 TransformedVector다(법선·접선·종접선 0 — 회전 시험 기대값, sin·cos는
// probe bit).
inline VmVec3 AvRotate(const AvCase& test, const VmVec3& vector, FunctionProbes& probes) noexcept {
    RotStackCase stack;
    stack.mode = test.rotationMode;
    stack.localSpace = test.localSpace;
    stack.space = test.rotationSpace;
    stack.invert = test.invertQuaternion;
    stack.additional = test.additional;
    stack.vectors[0] = AvRotVec(vector);
    for (usize index = 1; index < RotStackVectors; ++index) {
        stack.vectors[index] = RotVec{};
    }

    stack.yawPitchRoll = AvRotVec(test.yawPitchRoll);
    stack.axis = AvRotVec(test.rotationAxis);
    stack.angle = test.rotationAngle;
    for (usize component = 0; component < AvQuaternionComponents; ++component) {
        stack.quaternion.v[component] = test.quaternion[component];
    }

    stack.additionalYawPitchRoll = AvRotVec(test.additionalYawPitchRoll);
    // 한 번 계산해 각을 모으고 probe bit를 담아 다시 계산한다(각은 sin·cos 결과에 기대지 않는다).
    RotTrig trig;
    RotVec out[RotStackVectors];
    RotStackExpected(stack, trig, out);
    for (usize index = 0; index < trig.count; ++index) {
        trig.sines[index] = probes.SineRadians(trig.angles[index]);
        trig.cosines[index] = probes.CosineRadians(trig.angles[index]);
    }

    trig.collecting = false;
    RotStackExpected(stack, trig, out);
    return VmVec3{{out[0].v[0], out[0].v[1], out[0].v[2]}};
}

// From Point의 T와 Output.Module.NormalizedFalloff다.
inline VmVec3 AvFromPointOf(const AvCase& test, FunctionProbes& probes, AvExpected& out) noexcept {
    // E = Transform Vector(Origin Offset → Simulation, 크기 없이) + Velocity Origin.
    const RotVec offset =
        RotToSimulation(AvRotVec(test.originOffset), test.originSpace, test.localSpace);
    VmVec3 origin;
    if (test.overrideOrigin) {
        origin = test.origin;
    } else if (!test.localSpace) {
        origin = AvOwnerPosition;
    }

    DistanceRangeCase range;
    if (test.overrideDefaultPosition) {
        range.start = test.defaultPosition;
    } else if (test.writePosition) {
        range.start = test.position;
    }

    for (usize axis = 0; axis < VmVector3; ++axis) {
        range.end.v[axis] = offset.v[axis] + origin.v[axis];
    }

    range.distance = test.constrain;
    // fallback(무작위 단위 벡터)은 두 위치가 같을 때만 쓰인다 — 그 경우는 samePoint로 따로 본다.
    range.fallback = VmVec3{};
    out.samePoint = AvSameBits(range.start.v, range.end.v, VmVector3);
    const DistanceRangeExpected distance = DistanceRangeOf(range, probes);
    out.falloff = distance.range;

    // S = Use Falloff Distance ? (Within ? Lerp(Y, X, pow(d, max(e, 1e−5))) : 0) : Velocity Speed.
    float speed = test.speed;
    if (test.useFalloff) {
        const float nearSpeed = test.speed * test.nearFar[0];
        const float farSpeed = test.speed * test.nearFar[1];
        const float exponent = VmMax(test.exponent, platform::BitCast<float>(AvExponentFloorBits));
        const float curve = probes.Pow(distance.range, exponent);
        speed = distance.within ? AvLerp(farSpeed, nearSpeed, curve) : 0.0f;
    }

    out.speed = speed;
    VmVec3 transformed;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        transformed.v[axis] = speed * distance.vector.v[axis];
    }

    return transformed;
}

// In Cone의 T(회전 앞)와 Output.Module.ConeAxis다(행 row의 seed).
inline VmVec3 AvInConeOf(const AvCase& test, FunctionProbes& probes, AvExpected& out,
                         usize row) noexcept {
    // A = Direction And Length Safe(Cone Axis, (1, 0, 0), 1e−5).
    float length = 0.0f;
    bool below = false;
    probes.SafeDirection(test.coneAxis, ConeUnitX, platform::BitCast<float>(ConeThresholdBits),
                         out.coneAxis, length, below);

    // α = UseVelDistribution ? Cone Angle × Saturate(RandomRange(Lerp(1, −0.5, Saturate(m)), 1))
    // : Cone Angle. 무작위 호출은 Select의 두 입력을 모두 낮추므로 늘 번호 하나를 쓴다.
    const float distribution = VmClamp(test.distribution, 0.0f, 1.0f);
    const RandomSeeds seeds = AvSeeds(test, AvRandomRangeSeed, row, AvRandomRangeCounter);
    const float random = RandomExpectedFloat(seeds, AvLerp(1.0f, -0.5f, distribution), 1.0f);
    const float scaled = test.coneAngle * VmClamp(random, 0.0f, 1.0f);

    ConeCase cone;
    cone.angle = test.useVelDistribution ? scaled : test.coneAngle;
    cone.scale = test.speed;
    cone.distribution = 1.0f;
    cone.radial = 360.0f;
    cone.seed = test.seed;
    cone.axis = out.coneAxis;
    cone.inner = test.innerCone;
    cone.angleInput = test.coneAngleMode;
    cone.rotation = true;
    cone.endcaps = false;
    cone.random = true;
    cone.fixedSeed = true;
    // 원뿔 함수의 seed 셋은 모듈 seed 셋과 같다(Fixed·Override·Seed = Random Seed 전파).
    const RandomSeeds coneSeeds = AvSeeds(test, test.seed, row, AvConeCounterBase + 1);
    cone.seed = coneSeeds.s1;
    cone.perParticle = !test.fixedSeed;
    cone.particle = static_cast<int32>(row);
    cone.callIdBase =
        RandomCallId(plume_compiler_test::SystemEmitterA, PlumeScriptRole::ParticleSpawn, 0);
    cone.group = coneSeeds.s3;
    const ConeExpected point = ConeExpectedOf(cone, AvConeCounterBase, probes);
    if (!test.useConeFalloff) {
        return point.vector;
    }

    // T = V × Lerp(1, pow(Saturate(N · A), k × 10), k), k = Saturate(Speed Falloff From Cone Axis).
    const float amount = VmClamp(test.speedFalloff, 0.0f, 1.0f);
    const float along = VmClamp(VmDot(point.normal.v, out.coneAxis.v, VmVector3), 0.0f, 1.0f);
    const float power = probes.Pow(along, amount * 10.0f);
    const float scale = AvLerp(1.0f, power, amount);
    VmVec3 transformed;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        transformed.v[axis] = point.vector.v[axis] * scale;
    }

    return transformed;
}

inline AvExpected AvExpectedOf(const AvCase& test, FunctionProbes& probes, usize row) noexcept {
    AvExpected out;
    VmVec3 transformed;
    if (test.mode == AvFromPoint) {
        // From Point는 회전하지 않는다(최종 맵 switch가 From Point 쓰기 맵을 고른다).
        transformed = AvFromPointOf(test, probes, out);
    } else {
        if (test.mode == AvLinear) {
            for (usize axis = 0; axis < VmVector3; ++axis) {
                transformed.v[axis] = test.velocity.v[axis] * test.speedScale;
            }
        } else {
            transformed = AvInConeOf(test, probes, out, row);
        }

        transformed = AvRotate(test, transformed, probes);
    }

    // Particles.Velocity = T + Particles.Velocity(앞 모듈이 쓰지 않으면 0).
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.velocity.v[axis] = transformed.v[axis] + test.prior.v[axis];
    }

    return out;
}

// Add Velocity 호출 만들기다(모듈 시험과 사슬 시험).

// 기본값과 bit가 다르면 name(타입 type)에 value를 쓴다.
inline void AvWrite(BenchChain& chain, StringView name, StringView type, const float* value,
                    const float* base, usize count) noexcept {
    if (AvSameBits(value, base, count)) {
        return;
    }

    Array<uint8> bytes = plume_compiler_test::FloatBytes({value[0]});
    for (usize index = 1; index < count; ++index) {
        const Array<uint8> next = plume_compiler_test::FloatBytes({value[index]});
        plume_compiler_test::Need(bytes.TryAppend(next.View()).IsOk(), "add velocity bytes failed");
    }

    chain.Write(name, type, bytes);
}

// 앞 모듈 쓰기와 모듈 입력 override(별칭 이름 AddVelocity.<입력>)다.
inline void AvInputs(BenchChain& chain, const AvCase& test) noexcept {
    const AvCase base;
    if (test.writePosition) {
        chain.Write("Particles.Position", "position",
                    plume_compiler_test::FloatBytes(
                        {test.position.v[0], test.position.v[1], test.position.v[2]}));
    }

    if (test.writePrior) {
        chain.Write(
            AvVelocityName, "vec3",
            plume_compiler_test::FloatBytes({test.prior.v[0], test.prior.v[1], test.prior.v[2]}));
    }

    AvWrite(chain, "AddVelocity.Velocity", "vec3", test.velocity.v, base.velocity.v, VmVector3);
    AvWrite(chain, "AddVelocity.Velocity Speed Scale", "float", &test.speedScale, &base.speedScale,
            1);
    AvWrite(chain, "AddVelocity.Velocity Speed", "float", &test.speed, &base.speed, 1);
    BenchWriteBoolIfChanged(chain, "AddVelocity.Use Falloff Distance", test.useFalloff,
                            base.useFalloff);
    AvWrite(chain, "AddVelocity.Constrain To Radius", "float", &test.constrain, &base.constrain, 1);
    BenchWriteBoolIfChanged(chain, "AddVelocity.Invert Velocity Falloff", test.invert, base.invert);
    AvWrite(chain, "AddVelocity.Radius Falloff Near / Far", "vec2", test.nearFar, base.nearFar,
            AvNearFarComponents);
    AvWrite(chain, "AddVelocity.Radius Falloff Exponent", "float", &test.exponent, &base.exponent,
            1);
    AvWrite(chain, "AddVelocity.Origin Offset", "vec3", test.originOffset.v, base.originOffset.v,
            VmVector3);
    BenchWriteIntIfChanged(chain, "AddVelocity.Origin Offset Coordinate Space",
                           PlumeCoordinateSpaceTypeName, test.originSpace, base.originSpace);
    if (test.overrideOrigin) {
        chain.Write("AddVelocity.Velocity Origin", "position",
                    plume_compiler_test::FloatBytes(
                        {test.origin.v[0], test.origin.v[1], test.origin.v[2]}));
    }

    if (test.overrideDefaultPosition) {
        chain.Write(
            "AddVelocity.Default Position", "position",
            plume_compiler_test::FloatBytes(
                {test.defaultPosition.v[0], test.defaultPosition.v[1], test.defaultPosition.v[2]}));
    }

    AvWrite(chain, "AddVelocity.Cone Axis", "vec3", test.coneAxis.v, base.coneAxis.v, VmVector3);
    AvWrite(chain, "AddVelocity.Cone Angle", "float", &test.coneAngle, &base.coneAngle, 1);
    AvWrite(chain, "AddVelocity.Inner Cone Angle", "float", &test.innerCone, &base.innerCone, 1);
    BenchWriteBoolIfChanged(chain, "AddVelocity.UseVelDistribution", test.useVelDistribution,
                            base.useVelDistribution);
    AvWrite(chain, "AddVelocity.Distribution Along Cone Axis", "float", &test.distribution,
            &base.distribution, 1);
    BenchWriteBoolIfChanged(chain, "AddVelocity.UseConeFalloff", test.useConeFalloff,
                            base.useConeFalloff);
    AvWrite(chain, "AddVelocity.Speed Falloff From Cone Axis", "float", &test.speedFalloff,
            &base.speedFalloff, 1);
    BenchWriteIntIfChanged(chain, "AddVelocity.Random Seed", "int", test.seed, base.seed);
    BenchWriteIntIfChanged(chain, "AddVelocity.Rotation Coordinate Space",
                           PlumeCoordinateSpaceTypeName, test.rotationSpace, base.rotationSpace);
    AvWrite(chain, "AddVelocity.Yaw / Pitch / Roll", "vec3", test.yawPitchRoll.v,
            base.yawPitchRoll.v, VmVector3);
    AvWrite(chain, "AddVelocity.Rotation Axis", "vec3", test.rotationAxis.v, base.rotationAxis.v,
            VmVector3);
    AvWrite(chain, "AddVelocity.Rotation Angle", "float", &test.rotationAngle, &base.rotationAngle,
            1);
    AvWrite(chain, "AddVelocity.Rotation Quaternion", "quat", test.quaternion, base.quaternion,
            AvQuaternionComponents);
    BenchWriteBoolIfChanged(chain, "AddVelocity.Invert Rotation Quaternion", test.invertQuaternion,
                            base.invertQuaternion);
    AvWrite(chain, "AddVelocity.Additional Yaw / Pitch / Roll", "vec3",
            test.additionalYawPitchRoll.v, base.additionalYawPitchRoll.v, VmVector3);
}

// 앞 쓰기 → Add Velocity 호출(static은 호출 핀) → 출력 두 값 옮기기다.
inline void AvBuild(BenchFunctionEmitter& function, const AvCase& test) noexcept {
    AvInputs(function.spawn, test);
    const Guid call = function.Call(AvCallName, PlumeEngineScriptAddVelocityId,
                                    {{"Source", "parameterMap"},
                                     {"Velocity Mode", PlumeVelocityModeTypeName, true},
                                     {"Rotation Mode", PlumeRotationModeTypeName, true},
                                     {"Additional Quaternion Rotation", "bool", true},
                                     {"Cone Angle Mode", PlumeAngleInputTypeName, true},
                                     {"Fixed Random Seed", "bool", true},
                                     {"Override Seed", "bool", true},
                                     {"Randomness Mode", PlumeRandomnessModeTypeName, true}},
                                    {{"Dest", "parameterMap"}});
    function.SetInt(call, "Velocity Mode", test.mode);
    function.SetInt(call, "Rotation Mode", test.rotationMode);
    function.SetBool(call, "Additional Quaternion Rotation", test.additional);
    function.SetInt(call, "Cone Angle Mode", test.coneAngleMode);
    function.SetBool(call, "Fixed Random Seed", test.fixedSeed);
    function.SetBool(call, "Override Seed", test.overrideSeed);
    function.SetInt(call, "Randomness Mode", test.randomnessMode);
    function.spawn.Then(call);
    if (test.mode == AvFromPoint) {
        function.spawn.Copy("Output.AddVelocity.NormalizedFalloff", AvFalloffName, "float");
    } else if (test.mode == AvInCone) {
        function.spawn.Copy("Output.AddVelocity.ConeAxis", AvConeAxisName, "vec3");
    }
}

} // namespace rocks::plume_cook_test
