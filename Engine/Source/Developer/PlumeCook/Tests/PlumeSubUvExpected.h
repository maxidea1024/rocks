#pragma once

#include "PlumeShapeExpected.h"

// SubUV Animation V2 1.2 기대 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.22-SubUvAnimation.ko.md "식"): Manual 설정의 프레임 범위(M20·M11), 모드별 프레임
// 색인(Linear M1·Infinite Loop M17·Direct Index M16), Set Bool By Timer를 판독 테이블 차례로
// 계산한다. 곱·덧셈은 노드 하나마다 반올림 하나다.
namespace rocks::plume_cook_test {

// `SubUV Animation Mode`(PlumeSubUvLookupModeV2) 값이다.
inline constexpr int32 SubUvLinear = 0;
inline constexpr int32 SubUvCurve = 1;
inline constexpr int32 SubUvRandom = 2;
inline constexpr int32 SubUvInfiniteLoop = 3;
inline constexpr int32 SubUvDirectIndex = 4;
// `Playback Mode`(PlumeFpsPlayrate)·`Loop Range Boundary`(PlumeWrapClamp) 값이다.
inline constexpr int32 SubUvLoopsPerSecond = 0;
inline constexpr int32 SubUvFramesPerSecond = 1;
inline constexpr int32 SubUvClamp = 0;
inline constexpr int32 SubUvWrap = 1;
// `Evaluation Type`(PlumeRandomnessEvaluation) 값이다.
inline constexpr int32 SubUvSpawnOnly = 0;
inline constexpr int32 SubUvEveryFrame = 1;
// Random Start Frame Integer 호출(M8)의 저장 Seed다(전파 목록이 없어 저장 값 그대로).
inline constexpr int32 SubUvStartFrameSeed = -1;
// UE 그래프 상수다: 섞지 않는 Linear의 정수 색인 당김(Op_54), Infinite Loop 섞기 경계(Convert_12),
// 섞지 않는 Random 위 끝 더함.
inline constexpr float SubUvNonBlendNudge = 0.000977f;
inline constexpr float SubUvLoopEdge = 0.99999f;
inline constexpr float SubUvRandomEdge = 0.99f;

// Manual 설정 SubUV 호출의 static과 입력이다(기본값은 모듈 기본값 — 설정만 Manual).
struct SubUvCall {
    int32 mode = SubUvLinear;
    bool useStartFrame = false;
    bool useEndFrame = false;
    // Is SubUV Blending Enabled On Renderer.
    bool blend = false;
    int32 startOverride = 0;
    int32 endOverride = 63;
    VmVec2 size{{8.0f, 8.0f}};
    float lookupScale = 1.0f;
    int32 startFrameOffset = 0;
    int32 playbackMode = SubUvLoopsPerSecond;
    float playRate = 1.0f;
    int32 framesPerSecond = 64;
    float startTimeOffset = 0.0f;
    int32 boundary = SubUvWrap;
    VmVec2 loopBoundary{{0.0f, 1.0f}};
    bool indexByXY = false;
    bool truncateY = true;
    float directIndex = 0.0f;
    float x = 0.0f;
    float y = 0.0f;
    // 난수 static(Random 모드 Float 호출에 전파된다 — 06.12.22절)과 입력이다.
    bool randomStartFrame = false;
    int32 evaluationType = SubUvEveryFrame;
    bool overrideSeed = false;
    bool fixedSeed = false;
    int32 randomSeed = 0;
    float randomInterval = 0.1f;
};

// M20·M11 뒤 프레임 범위다(S·E, C, F).
struct SubUvFrames {
    float start = 0.0f;
    float end = 0.0f;
    int32 count = 0;
    float fraction = 0.0f;
};

inline SubUvFrames SubUvFramesOf(const SubUvCall& call) noexcept {
    SubUvFrames out;
    out.start = call.useStartFrame ? static_cast<float>(call.startOverride) : 0.0f;
    if (call.useEndFrame) {
        out.end = static_cast<float>(call.endOverride);
    } else {
        const float cells = call.size.v[0] * call.size.v[1];
        out.end = cells - 1.0f;
    }

    const float span = VmMax(out.start, out.end) - VmMin(out.start, out.end);
    out.count = VmF2i(span);
    out.fraction = 1.0f / VmMax(span, 1.0f);
    return out;
}

// W(t): [0, 1] 접기다(t < 0이면 1 − 접은 |t|, 양의 정수는 1, 0과 음의 정수는 0).
inline float SubUvWrap01(float t) noexcept {
    if (t < 0.0f) {
        const float magnitude = -t;
        const float rest = VmFmod(magnitude, 1.0f);
        const float folded = rest == 0.0f && magnitude > 0.0f ? 1.0f : rest;
        return 1.0f - folded;
    }

    const float rest = VmFmod(t, 1.0f);
    return rest == 0.0f && t > 0.0f ? 1.0f : rest;
}

// T = (L + N) + i2f(Start Frame Offset) × F다.
inline float SubUvIndexOf(const SubUvCall& call, const SubUvFrames& frames, float local,
                          float normalizedStart) noexcept {
    const float sum = local + normalizedStart;
    const float offset = static_cast<float>(call.startFrameOffset) * frames.fraction;
    return sum + offset;
}

// Linear·Curve(M1)의 프레임 색인이다.
inline float SubUvLinearOf(const SubUvCall& call, const SubUvFrames& frames, float t) noexcept {
    if (call.useStartFrame || call.useEndFrame) {
        const float end = call.blend ? frames.end : frames.end + 1.0f;
        return ShapeLerp(frames.start, end, SubUvWrap01(t));
    }

    if (call.blend) {
        const float head = t * static_cast<float>(frames.count);
        const float steps = VmMax(VmCeil(t < 0.0f ? -t : t), 1.0f);
        const float keep = 1.0f - 1.0f / steps;
        const float tail = keep * t;
        const float index = head + tail;
        return t < 0.0f ? index - 1.0f : index;
    }

    const float nudged = VmFmod(t, 1.0f) == 0.0f ? t - SubUvNonBlendNudge : t;
    return nudged * static_cast<float>(frames.count + 1);
}

// Infinite Loop 상태다(Particles.<호출>.AccumulatedLoopTime·DoOnce).
struct SubUvLoopState {
    float accumulated = 0.0f;
    bool once = false;
};

// M15: L = ((R × P) × Playback Time) + A이고 상태를 넘긴다. P는 재생 배율이다(UsePlayRateScale
// 거짓이면 1, 참이면 SampleCurve(Playback Scale Curve, …) — PU8e3b golden이 커브 표본을 준다).
inline float SubUvLoopLocalOf(const SubUvCall& call, const SubUvFrames& frames, float playbackTime,
                              SubUvLoopState& state, float playScale = 1.0f) noexcept {
    const float rate = call.playbackMode == SubUvLoopsPerSecond
                           ? call.playRate
                           : frames.fraction * static_cast<float>(call.framesPerSecond);
    const float scaled = rate * playScale;
    const float product = scaled * playbackTime;
    const float base = state.once ? state.accumulated : state.accumulated + call.startTimeOffset;
    const float local = product + base;
    state.accumulated = local;
    state.once = true;
    return local;
}

// Infinite Loop(M17)의 프레임 색인이다.
inline float SubUvLoopIndexOf(const SubUvCall& call, const SubUvFrames& frames, float t) noexcept {
    const float x = call.loopBoundary.v[0];
    const float y = call.loopBoundary.v[1];
    const float f = frames.fraction;
    const float low = x < 0.0f ? x - f * (-x) : x;
    const float y1 = y - 1.0f;
    float high = 0.0f;
    if (call.blend) {
        const float scaled = f * y1;
        const float edge = y1 + SubUvLoopEdge;
        const float sum = scaled + edge;
        high = call.useEndFrame ? sum - y1 * f : sum;
    } else {
        const float extra = call.useStartFrame || call.useEndFrame ? 0.0f : f * y;
        const float top = y + extra;
        high = top - f;
    }

    const float u = call.boundary == SubUvClamp ? VmClamp(t, low, high) : t;
    if (call.useStartFrame || call.useEndFrame) {
        return ShapeLerp(frames.start, frames.end, SubUvWrap01(u));
    }

    return u * static_cast<float>(frames.count);
}

// Direct Index(M16)의 프레임 색인이다(행에 Z.Y를 곱함 — UE 그래프 그대로, PUD122).
inline float SubUvDirectOf(const SubUvCall& call) noexcept {
    if (!call.indexByXY) {
        return call.directIndex;
    }

    const float sx = call.size.v[0];
    const float sy = call.size.v[1];
    const float row = call.truncateY ? VmFloor(call.y) : call.y;
    const float column = call.x < 0.0f ? VmFmod(sx - VmFmod(-call.x, sx), sx) : VmFmod(call.x, sx);
    const float clampedColumn = VmMin(column, sx - 1.0f);
    const float clampedRow = VmMin(VmFmod(row, sy), sy - 1.0f);
    const float rowStart = clampedRow * sy;
    return clampedColumn + rowStart;
}

// Random(M2·M3) 난수 범위다: [min(S, E), max(S, E) + (섞기 ? 0 : 0.99)).
inline float SubUvRandomMin(const SubUvFrames& frames) noexcept {
    return VmMin(frames.start, frames.end);
}

inline float SubUvRandomMax(const SubUvCall& call, const SubUvFrames& frames) noexcept {
    return VmMax(frames.start, frames.end) + (call.blend ? 0.0f : SubUvRandomEdge);
}

// Set Bool By Timer 출력이다.
struct SubUvTimer {
    bool active = false;
    float attribute = 0.0f;
};

// m = max(Attribute − Delta, 0), Active = m > 0, Attribute' = (¬Active ∧ Trigger) ? Amount : m.
inline SubUvTimer SetBoolByTimerOf(float amount, float attribute, float delta,
                                   bool trigger) noexcept {
    SubUvTimer out;
    const float remaining = VmMax(attribute - delta, 0.0f);
    out.active = remaining > 0.0f;
    out.attribute = !out.active && trigger ? amount : remaining;
    return out;
}

// 갱신 단계 결정성 seed 셋이다(06.12.15절 — 모듈의 seed 난수 호출은 하나라 호출 번호 1, CallID 읽기
// 차례 n = 0): Fixed면 s1 = Override ? Seed : G, s2 = s3 = 0. 아니면 s1 = UniqueID, s2 = (Spawn
// Only ? CallID(ParticleUpdate, 0) : Engine.System.TickCount), s3 = Override ? Seed : G.
inline RandomSeeds SubUvSeeds(int32 evaluation, bool overrideSeed, bool fixedSeed, int32 seed,
                              int32 unique, int32 tickCount, int32 group) noexcept {
    RandomSeeds seeds;
    if (fixedSeed) {
        seeds.s1 = overrideSeed ? seed : group;
        return seeds;
    }

    seeds.s1 = unique;
    seeds.s2 = evaluation == SubUvSpawnOnly ? RandomCallId(plume_compiler_test::SystemEmitterA,
                                                           PlumeScriptRole::ParticleUpdate, 0)
                                            : tickCount;
    seeds.s3 = overrideSeed ? seed : group;
    return seeds;
}

// Random 모드 Float 호출(M3·M2)의 seed 셋이다(모듈 난수 static 넷 전파).
inline RandomSeeds SubUvRandomSeeds(const SubUvCall& call, int32 unique, int32 tickCount,
                                    int32 group) noexcept {
    return SubUvSeeds(call.evaluationType, call.overrideSeed, call.fixedSeed, call.randomSeed,
                      unique, tickCount, group);
}

// M8: N = F × i2f(Calculate Random Range Integer(0, C)) — 저장 값 Spawn Only·Seed −1·나머지 거짓.
inline float SubUvNormalizedStartOf(const SubUvFrames& frames, int32 unique, int32 tickCount,
                                    int32 group) noexcept {
    const RandomSeeds seeds =
        SubUvSeeds(SubUvSpawnOnly, false, false, SubUvStartFrameSeed, unique, tickCount, group);
    const int32 frame = RandomExpectedInteger(seeds, 0, frames.count);
    return frames.fraction * static_cast<float>(frame);
}

// Random 모드 행 상태다: RandomSubUVTimer와 공용 Particles.SubImageIndex(Every Frame Active 갈래가
// 읽는다 — 처음엔 생성이 쓴 값).
struct SubUvRandomState {
    float timer = 0.0f;
    float common = 0.0f;
};

// Random 모드 한 프레임 색인이다: Spawn Only는 M3, Every Frame은 M2(Set Bool By Timer — Active면
// 공용 값 유지, 아니면 새 난수). alternate면 쓰기가 모듈 이름공간이라 공용 값이 바뀌지 않는다.
inline float SubUvRandomStep(const SubUvCall& call, const SubUvFrames& frames,
                             const RandomSeeds& seeds, float delta, bool alternate,
                             SubUvRandomState& state) noexcept {
    const float fresh =
        RandomExpectedFloat(seeds, SubUvRandomMin(frames), SubUvRandomMax(call, frames));
    if (call.evaluationType == SubUvSpawnOnly) {
        return fresh;
    }

    const SubUvTimer timer = SetBoolByTimerOf(call.randomInterval, state.timer, delta, true);
    state.timer = timer.attribute;
    const float value = timer.active ? state.common : fresh;
    if (!alternate) {
        state.common = value;
    }

    return value;
}

} // namespace rocks::plume_cook_test
