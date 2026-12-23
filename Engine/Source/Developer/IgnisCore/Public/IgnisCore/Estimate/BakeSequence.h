#pragma once

#include <Base/Types.h>
#include <StaticLighting/LightBakeKey.h>

// 굽기 표본열이다(Docs/Design/Ignis 7.3·14.10.5절, 결정 IGD71). 경로의 정점마다 Owen으로 섞은 4차원
// Sobol 점 하나를 뽑고, 다음 정점은 seed를 갈아 새 묶음을 쓴다(UE path tracer
// PathTracingRandomSequence.ush와 같은 구조). 정수 연산뿐이라 HLSL(IG9)이 같은 bit를 낸다. 상수는
// 이 파일에만 적는다.
namespace rocks::ignis {

// 점 하나의 네 값이다. 모두 [0, 1)이고 2^-24의 배수라 float로 정확하다.
struct BakeSample4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

namespace bake_sequence {

// Sobol 차원 수와 점 번호 bit 수다.
inline constexpr uint32 Dimensions = 4;
inline constexpr uint32 Bits = 32;

// 32 bit를 거꾸로 놓는다.
constexpr uint32 ReverseBits(uint32 value) noexcept {
    value = ((value >> 1) & 0x55555555u) | ((value & 0x55555555u) << 1);
    value = ((value >> 2) & 0x33333333u) | ((value & 0x33333333u) << 2);
    value = ((value >> 4) & 0x0f0f0f0fu) | ((value & 0x0f0f0f0fu) << 4);
    value = ((value >> 8) & 0x00ff00ffu) | ((value & 0x00ff00ffu) << 8);
    return (value >> 16) | (value << 16);
}

// 정수 해시다(UE StrongIntegerHash — hash-prospector의 두 번 곱하기 형).
constexpr uint32 Hash(uint32 value) noexcept {
    value ^= value >> 16;
    value *= 0x21f0aaadu;
    value ^= value >> 15;
    value *= 0xf35a2d97u;
    value ^= value >> 15;
    return value;
}

// 해시 상태에 값 하나를 더 섞는다. 더하는 상수는 0이 이어질 때 상태가 0에 머물지 않게 한다.
constexpr uint32 HashCombine(uint32 state, uint32 value) noexcept {
    return Hash(state ^ value) + 0x9e3779b9u;
}

// 낮은 bit가 높은 bit에만 영향을 주는 섞기다(Laine–Karras 순열 — Burley 2020의 상수).
constexpr uint32 LaineKarras(uint32 value, uint32 seed) noexcept {
    value += seed;
    value ^= value * 0x6c50b47cu;
    value ^= value * 0xb82f1e52u;
    value ^= value * 0xc7afe638u;
    value ^= value * 0x8d22f6e6u;
    return value;
}

// 높은 bit부터 차례로 뒤섞는 Owen scrambling이다(Burley 2020 nested_uniform_scramble_base2). 앞
// 2^k개 번호의 묶음은 다른 2^k개 묶음으로 통째로 옮겨지므로 층화가 남는다. bit 뒤집기는 이 함수
// 안에만 있다. 부르는 쪽이 뒤집은 번호를 주면 층화가 깨진다.
constexpr uint32 OwenScramble(uint32 value, uint32 seed) noexcept {
    return ReverseBits(LaineKarras(ReverseBits(value), seed));
}

// 방향 수 테이블이다(columns[차원][번호 bit]).
struct SobolDirections {
    uint32 columns[Dimensions][Bits] = {};
};

// Joe–Kuo 테이블(new-joe-kuo-6)의 처음 네 차원에서 방향 수를 만든다. 차원 0은 van der Corput이다.
constexpr SobolDirections MakeSobolDirections() noexcept {
    // 차원 1부터의 원시 다항식 차수 s, 가운데 계수 a, 처음 m 값이다.
    constexpr uint32 MaxDegree = 3;
    constexpr uint32 Degrees[Dimensions - 1] = {1, 2, 3};
    constexpr uint32 Coefficients[Dimensions - 1] = {0, 1, 1};
    constexpr uint32 Initial[Dimensions - 1][MaxDegree] = {{1, 0, 0}, {1, 3, 0}, {1, 3, 1}};
    SobolDirections out;
    for (uint32 bit = 0; bit < Bits; ++bit) {
        out.columns[0][bit] = 1u << (Bits - 1 - bit);
    }

    for (uint32 dimension = 1; dimension < Dimensions; ++dimension) {
        const uint32 degree = Degrees[dimension - 1];
        const uint32 coefficient = Coefficients[dimension - 1];
        for (uint32 bit = 0; bit < Bits; ++bit) {
            if (bit < degree) {
                out.columns[dimension][bit] = Initial[dimension - 1][bit] << (Bits - 1 - bit);
                continue;
            }

            uint32 value = out.columns[dimension][bit - degree];
            value ^= value >> degree;
            for (uint32 term = 1; term < degree; ++term) {
                if (((coefficient >> (degree - 1 - term)) & 1u) != 0) {
                    value ^= out.columns[dimension][bit - term];
                }
            }

            out.columns[dimension][bit] = value;
        }
    }

    return out;
}

inline constexpr SobolDirections Directions = MakeSobolDirections();

// 번호 index의 Sobol 점 한 성분이다(32 bit 고정 소수).
constexpr uint32 Sobol(uint32 index, uint32 dimension) noexcept {
    uint32 value = 0;
    for (uint32 bit = 0; index != 0; ++bit, index >>= 1) {
        if ((index & 1u) != 0) {
            value ^= Directions.columns[dimension][bit];
        }
    }

    return value;
}

// 위 24 bit를 [0, 1) float로 바꾼다. 24 bit 정수는 float가 정확히 담으므로 반올림이 없다.
constexpr float ToUnitFloat(uint32 value) noexcept {
    constexpr uint32 DroppedBits = 8;
    constexpr float Scale = 1.0f / 16777216.0f;
    return static_cast<float>(value >> DroppedBits) * Scale;
}

} // namespace bake_sequence

// texel(또는 볼륨 표본점) 하나의 seed다. 할당 번호가 아니라 굽기 키를 넣으므로 관계없는 메시를
// 더하거나 빼도 다른 메시의 잡음이 바뀌지 않는다.
//
// 인자:
// - sceneSeed: BakeSceneSettings::seed.
// - key·subIndex·lod: 인스턴스 정체(BakeInstance).
// - texel: 할당 안 위치(y × 해상도 + x).
// - hemisphere: 앞면 0, 양면 texel의 뒷면 1.
//
// 예:
//   const uint32 seed = BakeTexelSeed(scene.settings.seed, instance.key, instance.subIndex,
//                                     instance.lod, y * resolution + x, 0);
//   BakeSequence sequence(seed, sampleIndex);
constexpr uint32 BakeTexelSeed(uint64 sceneSeed, const LightBakeKey& key, uint32 subIndex,
                               uint32 lod, uint32 texel, uint32 hemisphere) noexcept {
    constexpr uint32 WordBits = 32;
    const uint32 words[] = {static_cast<uint32>(sceneSeed),
                            static_cast<uint32>(sceneSeed >> WordBits),
                            static_cast<uint32>(key.low),
                            static_cast<uint32>(key.low >> WordBits),
                            static_cast<uint32>(key.high),
                            static_cast<uint32>(key.high >> WordBits),
                            subIndex,
                            lod,
                            texel,
                            hemisphere};
    uint32 state = 0;
    for (const uint32 word : words) {
        state = bake_sequence::HashCombine(state, word);
    }

    return state;
}

// 경로 하나의 표본열이다. 정점마다 Next4D를 한 번 부른다. 차원 배정은 14.10.5절 표다: x 광원
// 고르기, yz 광원 위 점, xy 다음 방향, w 러시안 룰렛.
//
// 값 형이고 상태는 seed 하나다. 같은 (seed, 표본 번호)는 늘 같은 열이다.
class BakeSequence {
public:
    constexpr BakeSequence(uint32 seed, uint32 sampleIndex) noexcept
        : seed_(seed), index_(sampleIndex) {
    }

    constexpr BakeSample4 Next4D() noexcept {
        const uint32 index = bake_sequence::OwenScramble(index_, Advance());
        BakeSample4 out;
        out.x = Component(index, 0);
        out.y = Component(index, 1);
        out.z = Component(index, 2);
        out.w = Component(index, 3);
        return out;
    }

private:
    // 다음 섞기 seed다. LCG(UE EvolveSobolSeed — Steele·Vigna 2022 상수) 상태를 해시해서 낸다.
    // LCG의 낮은 bit는 주기가 짧고 Laine–Karras는 seed의 낮은 bit로 표본의 가장 높은 bit를
    // 뒤집으므로 상태를 그대로 쓰지 않는다.
    constexpr uint32 Advance() noexcept {
        seed_ = seed_ * 0x915f77f5u + 0x93d765ddu;
        return bake_sequence::Hash(seed_);
    }

    constexpr float Component(uint32 index, uint32 dimension) noexcept {
        return bake_sequence::ToUnitFloat(
            bake_sequence::OwenScramble(bake_sequence::Sobol(index, dimension), Advance()));
    }

    uint32 seed_;
    uint32 index_;
};

} // namespace rocks::ignis
