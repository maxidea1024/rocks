// curl noise 포트의 GPU 함수다(Docs/Design/Plume/08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md
// 8.28.4절). CPU PlumeCurlNoise·PlumeJacobianSimplex(PlumeSimplexNoise.cpp — UE
// NiagaraSimplexNoise.cpp CPU 판)의 연산 차례를 그대로 옮긴다. UE GPU의 Random.ush
// JacobianSimplex_ALU가 아니다(PUD486). 곱셈 더하기 축약을 막도록 식마다 precise다.
//
// 포트 word: 0–2 seed offset xyz(float bit — PlumeSimplexNoiseOffset).
// PlumeVmOps.rsh·PlumeSimulation.rsh 뒤에 include한다.
#pragma once

static const uint PlumeCurlPcgMultiplier = 1664525u;
static const uint PlumeCurlPcgIncrement = 1013904223u;
static const float PlumeCurlGradientScaleX = 1.0f / 16384.0f;
static const float PlumeCurlGradientScaleY = 1.0f / 8192.0f;
static const float PlumeCurlGradientScaleZ = 1.0f / 4096.0f;
// 나눗셈 상수는 CPU constexpr float 값의 bit다(원문 상수 접기 차이를 막음).
static const float PlumeCurlSkew = asfloat(0x3EAAAAABu);
static const float PlumeCurlUnskew = asfloat(0x3E2AAAABu);
static const float PlumeCurlCornerOffset1 = asfloat(0x3E2AAAABu);
static const float PlumeCurlCornerOffset2 = asfloat(0x3EAAAAABu);
static const float PlumeCurlCornerOffset3 = 0.5f;
static const float PlumeCurlSmoothScale = asfloat(0x402EC33Eu);
static const float PlumeCurlInt32RangeEnd = 2147483648.0f;

// UE Rand3DPCG16: 성분마다 uint32 PCG 한 걸음, 섞기 두 번, 위 16 bit다.
uint3 PlumeCurlNoisePortRand3DPcg16(int3 p) {
    uint x = asuint(p.x) * PlumeCurlPcgMultiplier + PlumeCurlPcgIncrement;
    uint y = asuint(p.y) * PlumeCurlPcgMultiplier + PlumeCurlPcgIncrement;
    uint z = asuint(p.z) * PlumeCurlPcgMultiplier + PlumeCurlPcgIncrement;
    x += y * z;
    y += z * x;
    z += x * y;
    x += y * z;
    y += z * x;
    z += x * y;
    return uint3(x >> 16u, y >> 16u, z >> 16u);
}

// UE TruncToInt32 — int32 범위 밖·NaN은 0x80000000(CPU UeTruncToInt).
int PlumeCurlNoisePortTruncToInt(float value) {
    const uint inRange = PlumeMask(value >= -PlumeCurlInt32RangeEnd) &
                         PlumeMask(value < PlumeCurlInt32RangeEnd);
    const int truncated = (int)PlumeMaskF(inRange, value);
    return inRange != 0u ? truncated : asint(0x80000000u);
}

// UE FloorToInt32: I = TruncToInt32(F); I −= ((float)I > F) — 빼기는 감긴다.
int PlumeCurlNoisePortFloorToInt(float value) {
    const int truncated = PlumeCurlNoisePortTruncToInt(value);
    const uint borrow = ((float)truncated > value) ? 1u : 0u;
    return asint(asuint(truncated) - borrow);
}

// UE FMath::Clamp = Max(Min(X, Max), Min) — NaN이면 Max(CPU UeClamp).
float PlumeCurlNoisePortClamp(float value, float minimum, float maximum) {
    const float upper = PlumeSelectF(PlumeMask(value < maximum), value, maximum);
    return PlumeSelectF(PlumeMask(minimum < upper), upper, minimum);
}

// UE SimplexGvec.
float3 PlumeCurlNoisePortGvec(uint rand) {
    precise const float x = (float)(rand & 0x8000u) * PlumeCurlGradientScaleX - 1.0f;
    precise const float y = (float)(rand & 0x4000u) * PlumeCurlGradientScaleY - 1.0f;
    precise const float z = (float)(rand & 0x2000u) * PlumeCurlGradientScaleZ - 1.0f;
    return float3(x, y, z);
}

// UE FVector3f::Dot(왼쪽부터 더함).
float PlumeCurlNoisePortDot(float3 a, float3 b) {
    precise const float xx = a.x * b.x;
    precise const float yy = a.y * b.y;
    precise const float zz = a.z * b.z;
    precise const float partial = xx + yy;
    precise const float sum = partial + zz;
    return sum;
}

// 꼭짓점 하나의 기여를 J(행 i = 장 i의 d/dx·d/dy·d/dz·값)에 더한다.
void PlumeCurlNoisePortCorner(float3 v, float3 corner, inout float4 j0, inout float4 j1,
                              inout float4 j2) {
    precise const float3 rel = v - corner;
    precise const float hashX = 6.0f * corner.x + 0.5f;
    precise const float hashY = 6.0f * corner.y + 0.5f;
    precise const float hashZ = 6.0f * corner.z + 0.5f;
    const int3 cell =
        int3(PlumeCurlNoisePortFloorToInt(hashX), PlumeCurlNoisePortFloorToInt(hashY),
             PlumeCurlNoisePortFloorToInt(hashZ));
    const uint3 rand = PlumeCurlNoisePortRand3DPcg16(cell);
    const float3 g0 = PlumeCurlNoisePortGvec(rand.x);
    const float3 g1 = PlumeCurlNoisePortGvec(rand.y);
    const float3 g2 = PlumeCurlNoisePortGvec(rand.z);
    const float d0 = PlumeCurlNoisePortDot(g0, rel);
    const float d1 = PlumeCurlNoisePortDot(g1, rel);
    const float d2 = PlumeCurlNoisePortDot(g2, rel);
    const float squared = PlumeCurlNoisePortDot(rel, rel);
    precise const float doubled = squared + squared;
    const float s = PlumeCurlNoisePortClamp(doubled, 0.0f, 1.0f);
    precise const float valueInner = 3.0f - s;
    precise const float valueMid = -3.0f + s * valueInner;
    precise const float valuePoly = 1.0f + s * valueMid;
    precise const float value = PlumeCurlSmoothScale * valuePoly;
    precise const float derivativeInner = s * 12.0f;
    precise const float derivativeMid = 24.0f - derivativeInner;
    precise const float derivativePoly = -12.0f + s * derivativeMid;
    precise const float derivative = PlumeCurlSmoothScale * derivativePoly;
    precise const float scaled0 = derivative * d0;
    precise const float scaled1 = derivative * d1;
    precise const float scaled2 = derivative * d2;
    precise const float3 add0 = value * g0 + scaled0 * rel;
    precise const float3 add1 = value * g1 + scaled1 * rel;
    precise const float3 add2 = value * g2 + scaled2 * rel;
    precise const float3 sum0 = j0.xyz + add0;
    precise const float3 sum1 = j1.xyz + add1;
    precise const float3 sum2 = j2.xyz + add2;
    precise const float w0 = j0.w + value * d0;
    precise const float w1 = j1.w + value * d1;
    precise const float w2 = j2.w + value * d2;
    j0 = float4(sum0, w0);
    j1 = float4(sum1, w1);
    j2 = float4(sum2, w2);
}

// UE JacobianSimplex_ALU의 CPU 판(PlumeJacobianSimplex)이다.
void PlumeCurlNoisePortJacobian(float3 v, out float4 j0, out float4 j1, out float4 j2) {
    precise const float sumXy = v.x + v.y;
    precise const float sumXyz = sumXy + v.z;
    precise const float skew = sumXyz * PlumeCurlSkew;
    precise const float3 skewed = v + skew;
    const float3 tet = float3(PlumeFloorF(skewed.x), PlumeFloorF(skewed.y), PlumeFloorF(skewed.z));
    precise const float tetXy = tet.x + tet.y;
    precise const float tetXyz = tetXy + tet.z;
    precise const float unskew = tetXyz * PlumeCurlUnskew;
    precise const float3 base = tet - unskew;
    precise const float3 f = v - base;
    const float3 g = float3(f.x >= f.y ? 1.0f : 0.0f, f.y >= f.z ? 1.0f : 0.0f,
                            f.z >= f.x ? 1.0f : 0.0f);
    precise const float3 h = 1.0f - g.zxy;
    // CPU math::Min·Max와 같은 VM 규칙의 함수다(내장 min·max는 쓰지 않는다 — 8.26.4절).
    const float3 smaller = float3(PlumeMinF(g.x, h.x), PlumeMinF(g.y, h.y), PlumeMinF(g.z, h.z));
    const float3 larger = float3(PlumeMaxF(g.x, h.x), PlumeMaxF(g.y, h.y), PlumeMaxF(g.z, h.z));
    precise const float3 low = smaller - PlumeCurlCornerOffset1;
    precise const float3 high = larger - PlumeCurlCornerOffset2;
    j0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    j1 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    j2 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    precise const float3 corner1 = base + low;
    precise const float3 corner2 = base + high;
    precise const float3 corner3 = base + PlumeCurlCornerOffset3;
    PlumeCurlNoisePortCorner(v, base, j0, j1, j2);
    PlumeCurlNoisePortCorner(v, corner1, j0, j1, j2);
    PlumeCurlNoisePortCorner(v, corner2, j0, j1, j2);
    PlumeCurlNoisePortCorner(v, corner3, j0, j1, j2);
}

// SampleNoiseField(CurlNoisePort): XYZ + offset의 curl(J[1][2] − J[2][1], J[2][0] − J[0][2],
// J[0][1] − J[1][0]).
void PlumeCurlNoisePort_SampleNoiseField(uint base, uint x, uint y, uint z, out uint value0,
                                         out uint value1, out uint value2) {
    const float3 offset = float3(asfloat(PlumePortWord(base + 0u)), asfloat(PlumePortWord(base + 1u)),
                                 asfloat(PlumePortWord(base + 2u)));
    precise const float3 sample = float3(asfloat(x), asfloat(y), asfloat(z)) + offset;
    float4 j0;
    float4 j1;
    float4 j2;
    PlumeCurlNoisePortJacobian(sample, j0, j1, j2);
    precise const float curlX = j1.z - j2.y;
    precise const float curlY = j2.x - j0.z;
    precise const float curlZ = j0.y - j1.x;
    value0 = asuint(curlX);
    value1 = asuint(curlY);
    value2 = asuint(curlZ);
}
