#include "EngineShaderComputeProbes.h"
#include "PolyteTessellationProbe.h"
#include "SandboxShaders.h"

#include <Core/Math/MathUtility.h>
#include <Renderer/PolytePatchTable.h>

// 미리 푼 표와 대조하는 다층 표면 probe의 CPU 쪽이다(Docs/Design/LayeredSurface 8.5–8.7절 LS2b·
// LS2c1·LS2f, 8.9절 LS2g1). 기대값은 셰이더 식을 옮기지 않고 따로 푼 값이다. 연산 트리는 위층과
// 아래층이 덮거나 덮지 않는 네 조각의 빛을 하나씩 더했고, 모델 변환은 모델 정의에서 바로 냈다. 경로
// 추적의 유리와 매질의 식(Docs/Design/RayScene 10.14.8절)과 Polyte 변위의 격자(Docs/Design/Polyte
// 9.9절)도 같은 방식의 표라 여기서 돌린다.
namespace sandbox::engine_shaders {

namespace {

using namespace rocks;
using namespace rocks::graphics;

constexpr uint32 TableRecordWords = 4;

// 이어진 기록 묶음의 이름과 끝(그 다음 기록 번호)이다.
struct TableGroup {
    const char* name;
    uint32 end;
    // 0이면 표의 허용 오차를 쓴다.
    float tolerance = 0.0f;
};

// CS 한 그룹이 채우는 기록 표 하나다.
struct ProbeTable {
    const char* name;
    const shaders::ShaderTypeDesc* type;
    const float (*expected)[TableRecordWords];
    uint32 records;
    Span<const TableGroup> groups;
    float tolerance;
    // 셰이더가 Buffer<uint> ProbeWords로 읽는 값이다. 읽지 않으면 빈다.
    Span<const uint32> words = {};
};

// pow·exp를 거친 값의 허용 오차다.
constexpr float OperatorTolerance = 2.0e-4f;

constexpr float ExpectedOperators[][TableRecordWords] = {
    {0.3678794f, 0.1353353f, 0.0183156f, 1.0000000f},
    {0.3678794f, 0.1353353f, 0.0183156f, 0.2781801f},
    {0.2115595f, 0.0621631f, 0.0053670f, 0.5000000f},
    {0.3678794f, 0.1353353f, 0.0183156f, 0.1390901f},
    {0.0000000f, 0.0000000f, 0.0000000f, 1.0000000f},
    {0.0000000f, 0.0000000f, 0.0000000f, 0.8744722f},
    {0.0019793f, 0.0019793f, 0.0019793f, 1.0000000f},
    {0.0019793f, 0.0019793f, 0.0019793f, 0.2781801f},
    {0.8000000f, 0.4000000f, 0.0000000f, 0.2500000f},
    {0.6000000f, 0.2000000f, 1.0000000f, 0.1500000f},
    {0.5520000f, 0.5200000f, 0.1000000f, 0.6250000f},
    {0.4880000f, 0.3120000f, 0.6000000f, 0.4000000f},
    {0.7142857f, 0.4857143f, 0.0714286f, 0.4375000f},
    {0.5714286f, 0.2857143f, 0.8571429f, 0.2500000f},
    {0.6000000f, 0.6000000f, 0.1666667f, 0.7500000f},
    {0.5333333f, 0.4000000f, 0.6666667f, 0.2000000f},
    {0.5000000f, 0.7000000f, 0.2500000f, 1.0000000f},
    {0.5000000f, 0.5000000f, 0.5000000f, 0.2000000f},
    {0.0000000f, 0.0000000f, 0.0000000f, 0.0000000f},
    {0.0000000f, 0.0000000f, 0.0000000f, 0.0000000f},
    {0.7200000f, 0.7000000f, 0.4375000f, 1.0000000f},
    {0.4880000f, 0.3120000f, 0.6000000f, 0.6250000f},
    {0.3750000f, 0.5262578f, 0.0000000f, 0.0000000f},
    {0.4500000f, 0.3500000f, 0.2500000f, 0.5000000f},
    {0.6000000f, 0.2000000f, 1.0000000f, 0.5000000f},
    {0.2500000f, 0.5000000f, 0.0000000f, 0.0000000f},
    {0.4500000f, 0.3500000f, 0.2500000f, 0.5000000f},
    {0.6000000f, 0.2000000f, 1.0000000f, 0.5000000f},
    {0.2500000f, 0.5000000f, 0.0000000f, 0.0000000f},
    {0.7200000f, 0.7000000f, 0.4375000f, 1.0000000f},
    {0.4880000f, 0.3120000f, 0.6000000f, 0.6250000f},
    {0.3750000f, 0.5000000f, 0.0000000f, 0.0000000f},
};

constexpr uint32 OperatorRecords =
    static_cast<uint32>(sizeof(ExpectedOperators) / sizeof(ExpectedOperators[0]));

constexpr TableGroup OperatorGroups[] = {
    {"slab transmission", 8},
    {"weight", 10},
    {"vertical", 12},
    {"horizontal", 14},
    {"add", 18},
    {"empty vertical", 20},
    {"placement below two layers", 23},
    {"placement weights", 29},
    {"placement below grouped layers", OperatorRecords},
};

// 색 20 bit(감마 2, 파랑 6 bit)의 반 칸은 값 1에서 0.016이고 8 bit 아래 법선 차이도 그 안이다.
// 정수 칸(종류·단어 수·표지)은 이 한도에서 정확히 같아야 한다.
constexpr float ConversionTolerance = 0.02f;

// ClearCoat의 겉 거칠기 0.1은 최상층 데이터의 섞인 거칠기 0.225로 되읽는다(8.6절). 그 차이 0.125가
// 마지막 기록에 남는다.
constexpr float ExpectedConversions[][TableRecordWords] = {
    {1.0000f, 2.0000f, 32.0000f, 0.6000f},  {0.2500f, 0.1250f, 0.3750f, 0.3000f},
    {0.2700f, 0.1450f, 0.3950f, 0.3000f},   {0.0000f, 0.0000f, 0.0000f, 0.0000f},
    {0.3600f, 0.4800f, 0.8000f, 1.0000f},   {0.0000f, 0.0000f, 0.0000f, 0.0000f},
    {1.0000f, 0.0000f, 0.0000f, 0.0000f},   {0.0000f, 0.0000f, 0.0000f, 0.0000f},
    {0.0000f, 0.0000f, 0.0000f, 0.0000f},   {0.0000f, 0.0000f, 0.0000f, 0.0000f},
    {0.0000f, 0.0000f, 0.0000f, 0.0000f},   {0.0000f, 0.0000f, 0.0000f, 0.0000f},
    {0.0000f, 0.0000f, 0.0000f, 0.0000f},   {0.0000f, 0.0000f, 0.0000f, 0.0000f},
    {2.0000f, 3.0000f, 160.0000f, 0.6000f}, {0.5000f, 0.2500f, 0.7500f, 0.3000f},
    {0.0400f, 0.0400f, 0.0400f, 0.3000f},   {0.8000f, 0.4000f, 0.2000f, 0.7500f},
    {0.3600f, 0.4800f, 0.8000f, 1.0000f},   {0.0000f, 0.0000f, 0.0000f, 0.0000f},
    {2.0000f, 0.0000f, 0.0000f, 0.0000f},   {2.0000f, 3.0000f, 160.0000f, 0.6000f},
    {0.5000f, 0.2500f, 0.7500f, 0.3000f},   {0.0400f, 0.0400f, 0.0400f, 0.3000f},
    {0.8000f, 0.4000f, 0.2000f, 0.2500f},   {0.3600f, 0.4800f, 0.8000f, 1.0000f},
    {0.0000f, 0.0000f, 0.0000f, 0.0000f},   {6.0000f, 0.0000f, 0.0000f, 0.0000f},
    {2.0000f, 3.0000f, 160.0000f, 0.6000f}, {0.5000f, 0.2500f, 0.7500f, 0.3000f},
    {0.0400f, 0.0400f, 0.0400f, 0.3000f},   {37.0000f, 0.5000f, 1.0000f, 0.0000f},
    {0.3600f, 0.4800f, 0.8000f, 1.0000f},   {0.0000f, 0.0000f, 0.0000f, 0.0000f},
    {5.0000f, 0.0000f, 0.0000f, 0.0000f},   {2.0000f, 3.0000f, 32.0000f, 0.6000f},
    {0.5000f, 0.2500f, 0.7500f, 0.6000f},   {0.0400f, 0.0400f, 0.0400f, 0.2250f},
    {0.7500f, 0.2250f, -0.4800f, 0.6000f},  {0.3600f, 0.4800f, 0.8000f, 1.0000f},
    {0.0000f, 0.0000f, 0.0000f, 0.0000f},   {4.0000f, 0.0000f, 0.0000f, 0.1250f},
    {1.0000f, 2.0000f, 32.0000f, 0.6000f},  {0.5000f, 0.2500f, 0.7500f, 0.3000f},
    {0.0400f, 0.0400f, 0.0400f, 0.3000f},   {0.0000f, 0.0000f, 0.0000f, 0.0000f},
    {0.3600f, 0.4800f, 0.8000f, 1.0000f},   {0.0000f, 0.0000f, 0.0000f, 0.0000f},
    {1.0000f, 0.0000f, 0.0000f, 0.0000f},   {2.0000f, 4.0000f, 32.0000f, 0.6000f},
    {0.5000f, 0.2500f, 0.7500f, 0.3000f},   {0.0200f, 0.0200f, 0.0200f, 0.3000f},
    {0.5000f, 0.6500f, 0.8000f, 0.2000f},   {0.3600f, 0.4800f, 0.8000f, 1.0000f},
    {0.0000f, 0.0000f, 0.0000f, 0.0000f},   {8.0000f, 0.0000f, 0.0000f, 0.0000f},
    {1.0000f, 2.0000f, 32.0000f, 0.6000f},  {0.5000f, 0.2500f, 0.7500f, 0.3000f},
    {0.0400f, 0.0400f, 0.0400f, 0.3000f},   {0.0000f, 0.0000f, 0.0000f, 0.0000f},
    {0.3600f, 0.4800f, 0.8000f, 1.0000f},   {0.0000f, 0.0000f, 0.0000f, 0.0000f},
    {1.0000f, 0.0000f, 0.0000f, 0.0000f},   {5.0000f, 3.0000f, 32.0000f, 0.6000f},
    {0.5000f, 0.2500f, 0.7500f, 0.3000f},   {0.7000f, 0.5000f, 0.2000f, 0.3000f},
    {0.0000f, 0.0000f, 0.0000f, 0.0000f},   {0.3600f, 0.4800f, 0.8000f, 1.0000f},
    {0.0000f, 0.0000f, 0.0000f, 0.0000f},   {7.0000f, 0.0000f, 0.0000f, 0.0000f},
    {6.0000f, 3.0000f, 160.0000f, 0.6000f}, {0.5000f, 0.2500f, 0.7500f, 0.3000f},
    {0.9000f, 0.4000f, 0.0000f, 0.3000f},   {0.6000f, 0.0000f, 0.8000f, 0.6000f},
    {0.3600f, 0.4800f, 0.8000f, 1.0000f},   {4.0000f, 1.0000f, 201.0000f, 0.2500f},
    {9.0000f, 0.0000f, 0.0000f, 0.0000f},   {7.0000f, 3.0000f, 32.0000f, 0.6000f},
    {0.5000f, 0.2500f, 0.7500f, 0.3000f},   {0.5000f, 0.4000f, 0.0000f, 0.3000f},
    {0.2000f, 0.7000f, 45.0000f, 0.0000f},  {0.3600f, 0.4800f, 0.8000f, 1.0000f},
    {0.0000f, 0.0000f, 0.0000f, 0.0000f},   {13.0000f, 0.0000f, 0.0000f, 0.0000f},
};

constexpr uint32 ConversionRecords =
    static_cast<uint32>(sizeof(ExpectedConversions) / sizeof(ExpectedConversions[0]));

// 모델마다 기록 일곱이다(LayeredConversionProbes.rsf).
constexpr TableGroup ConversionGroups[] = {
    {"DefaultLit", 7},
    {"Unlit", 14},
    {"Subsurface", 21},
    {"TwoSidedFoliage", 28},
    {"SubsurfaceProfile", 35},
    {"ClearCoat", 42},
    {"ClearCoat without coat", 49},
    {"Cloth", 56},
    {"Cloth without fuzz", 63},
    {"Hair", 70},
    {"Eye", 77},
    {"Toon", ConversionRecords},
};

// fuzz 알베도와 부피 반사율은 맞춘 식이라 오차가 크다. 기대값은 fuzz lobe의 수치 적분과, 두께 1 m
// 등방 산란 slab의 Monte Carlo 추적(광자 20만 개)이다.
constexpr float FuzzAlbedoTolerance = 0.055f;
constexpr float VolumeAlbedoTolerance = 0.11f;
constexpr float FuzzLobeTolerance = 0.005f;

constexpr float ExpectedClosures[][TableRecordWords] = {
    {0.2415f, 0.1605f, 0.3687f, 0.5769f},
    {0.9382f, 0.7208f, 0.4478f, 0.1495f},
    {0.0651f, 1.0f, 0.0f, 0.0f},
    {1.0f, 1.0f, 0.5f, 0.0f},
    {5.0f, 1.0f, 0.5f, 0.0f},
    {1.0f, 1.0f, 0.2f, 0.0f},
    {0.5f, 0.3f, 0.1f, 0.6f},
    {0.3f, 0.3f, 0.0f, 0.6f},
    {0.8f, 0.0f, 0.4f, 0.6f},
    {0.04f, 0.04f, 0.04f, 0.0f},
    {0.04f, 0.04f, 0.04f, 0.2f},
    {0.04f, 0.04f, 0.04f, 0.0f},
};

constexpr uint32 ClosureRecords =
    static_cast<uint32>(sizeof(ExpectedClosures) / sizeof(ExpectedClosures[0]));

constexpr TableGroup ClosureGroups[] = {
    {"fuzz albedo", 1, FuzzAlbedoTolerance},
    {"volume albedo", 2, VolumeAlbedoTolerance},
    {"fuzz lobe", 3, FuzzLobeTolerance},
    {"model and marker", 6},
    {"approximate diffuse", 9},
    {"approximate F0", ClosureRecords},
};

// 두께 1 cm·MFP 1·2·4 cm인 coat의 투과는 두께 1 m로 바꾸면 exp(−1/1), exp(−1/2), exp(−1/4)이다.
// 사례 0의 무게는 반이 덮인 몫(1/2 + 투과/2)에 섞기 비율을 곱한 값이고, 거칠기는 coat의
// 퍼짐(분산)을 더한 값이다. 단순 배치는 무게와 위층 투과가 기본값(1, coverage 0)이다.
constexpr float ExpectedExports[][TableRecordWords] = {
    {3.0f, 3.0f, 1.0f, 0.0f},
    {0.51295f, 0.40163f, 0.25f, 0.29422f},
    {0.0f, 0.31623f, 0.94868f, 1.0f},
    {0.5f, 0.5f, 0.5f, 0.2f},
    {0.51295f, 0.60245f, 0.66705f, 0.31616f},
    {0.17098f, 0.20082f, 0.22235f, 0.60523f},
    {0.25f, 0.25f, 0.25f, 1.0f},
    {0.8f, 0.4f, 0.0f, 0.0f},
    {0.0f, 0.4f, 0.8f, 0.0f},
    {1.0f, 1.0f, 1.0f, 0.0f},
    {0.36788f, 0.60653f, 0.77880f, 0.5f},
    {0.36788f, 0.60653f, 0.77880f, 0.5f},
    {1.0f, 1.0f, 1.0f, 0.0f},
    {1.0f, 0.0f, 0.0f, 0.3f},
    {0.0f, 0.0f, 1.0f, 1.0f},
    {1.0f, 1.0f, 1.0f, 0.3f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.8f, 0.4f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {1.0f, 1.0f, 1.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {1.0f, 1.0f, 1.0f, 0.0f},
    {0.0f, 0.0f, 0.5f, 0.2f},
    {0.0f, 0.6f, 0.8f, 1.0f},
    {1.0f, 1.0f, 1.0f, 0.2f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.25f, 0.25f, 0.25f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {1.0f, 1.0f, 1.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 1.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {2.0f, 1.0f, 1.0f, 0.0f},
    {1.0f, 0.0f, 0.0f, 0.2f},
    {0.0f, 0.0f, 1.0f, 1.0f},
    {1.0f, 1.0f, 1.0f, 0.3f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.8f, 0.4f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {1.0f, 1.0f, 1.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
};

constexpr uint32 ExportRecords =
    static_cast<uint32>(sizeof(ExpectedExports) / sizeof(ExpectedExports[0]));

// 사례마다 기록 열둘이다(LayeredExportProbes.rsf).
constexpr TableGroup ExportGroups[] = {
    {"three closures", 12},
    {"bottom only", 24},
    {"opaque coat only", 36},
    {"nothing visible", 48},
    {"clear coat over scattering", ExportRecords},
};

// LayeredDecals.rsh의 식(base color·metallic·specular로 바꿔 블렌드하고, 바꾸며 생긴 차이는 덮지
// 않은 비율로 남긴다)을 따로 계산한 값이다. 사례마다 closure 둘, closure마다 기록 넷이다
// (LayeredDecalProbes.rsf).
constexpr float ExpectedDecals[][TableRecordWords] = {
    {0.8f, 0.4f, 0.2f, 0.5f},
    {0.04f, 0.04f, 0.04f, 0.8f},
    {1.0f, 2.0f, 4.0f, 0.6f},
    {0.0f, 0.0f, 1.0f, 0.5f},
    {0.5f, 0.25f, 0.1f, 0.3f},
    {0.1f, 0.2f, 0.5f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.6f, 0.8f, 10.0f},
    {0.2f, 0.6f, 0.4f, 0.9f},
    {0.08f, 0.08f, 0.08f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {1.0f, 0.0f, 0.0f, 10.0f},
    {0.2f, 0.6f, 0.4f, 0.9f},
    {0.08f, 0.08f, 0.08f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {1.0f, 0.0f, 0.0f, 10.0f},
    {0.5f, 0.4f, 0.4f, 0.5f},
    {0.04f, 0.04f, 0.04f, 0.4f},
    {0.5f, 1.0f, 2.0f, 0.6f},
    {0.0f, 0.0f, 1.0f, 0.5f},
    {0.30104f, 0.22708f, 0.20313f, 0.3f},
    {0.10917f, 0.20812f, 0.40708f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.6f, 0.8f, 10.0f},
    {0.2f, 0.1f, 0.05f, 0.2f},
    {0.61f, 0.31f, 0.16f, 0.8f},
    {1.0f, 2.0f, 4.0f, 0.15f},
    {0.70711f, 0.0f, 0.70711f, 0.125f},
    {0.125f, 0.0625f, 0.025f, 0.15f},
    {0.61281f, 0.39524f, 0.41281f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f},
    {0.70711f, 0.42426f, 0.56569f, 10.0f},
};

constexpr uint32 DecalRecords =
    static_cast<uint32>(sizeof(ExpectedDecals) / sizeof(ExpectedDecals[0]));

constexpr TableGroup DecalGroups[] = {
    {"uncovered", 8},
    {"covered", 16},
    {"half color", 24},
    {"roughness and normal", DecalRecords},
};

// 11.1절의 식을 따로 계산한 값이다(LayeredScatterProbes.rsf). 화소의 값은 8 bit와 색 부호의 오차를
// 갖는다. 마지막 두 줄의 specular는 F0 0.04를 closure의 색 부호로 저장했다가 읽은 가장 큰 성분 /
// 0.08이다. 파랑은 제곱근을 6 bit로 저장하므로 √0.04 = 12.6/63이 13/63이 되고, (13/63)² / 0.08 =
// 0.53225다.
constexpr float ExpectedScatters[][TableRecordWords] = {
    {15.87302f, 3.06711f, 36.79176f, 25.13904f},
    {0.0f, 0.375f, 1.0f, 0.55424f},
    {0.06271f, 0.02151f, 0.12029f, 0.0f},
    {0.00335f, 0.06595f, 0.00002f, 1.22749f},
    {0.0f, 0.00727f, 0.0f, 3.27331f},
    {0.74699f, 0.38582f, 0.02973f, 9.81994f},
    {0.99608f, 0.62428f, 0.63340f, 0.46238f},
    {0.99608f, 0.62428f, 0.63340f, 0.46238f},
    {0.8f, 0.4f, 0.2f, 5.0f},
    {0.6f, 0.3f, 0.15f, 5.0f},
    {1.0f, 0.0f, 0.53225f, 0.6f},
    {1.0f, 0.0f, 0.53225f, 0.6f},
};

constexpr uint32 ScatterRecords =
    static_cast<uint32>(sizeof(ExpectedScatters) / sizeof(ExpectedScatters[0]));

constexpr float ScatterPixelTolerance = 0.015f;

constexpr TableGroup ScatterGroups[] = {
    {"distance", 1, 2.0e-3f},
    {"code", 2, 1.0e-3f},
    {"kernel", 5, 1.0e-3f},
    {"transmittance", 6, 2.0e-3f},
    {"pixels", ScatterRecords, ScatterPixelTolerance},
};

// 11.2절의 연산마다 (두께, coverage, 거칠기)를 손으로 푼 값이다(LayeredRoughRefractionProbes.rsf).
// 거칠기 0.5, 두께 2 cm의 표준 편차는 0.0823939 × 2 = 0.1647878 cm다.
constexpr float ExpectedRoughRefractions[][TableRecordWords] = {
    {2.0f, 0.8f, 0.5f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f},         {2.0f, 0.8f, 0.5f, 0.0f},
    {3.0f, 0.8f, 0.5f, 0.0f}, {1.5f, 0.6f, 0.375f, 0.0f},       {1.0f, 0.4f, 0.25f, 0.0f},
    {1.0f, 0.4f, 0.5f, 0.0f}, {0.8f, 0.16479f, 0.8f, 0.16479f}, {1.0f, 0.0f, 1.0f, 0.01f},
};

constexpr uint32 RoughRefractionRecords =
    static_cast<uint32>(sizeof(ExpectedRoughRefractions) / sizeof(ExpectedRoughRefractions[0]));

constexpr TableGroup RoughRefractionGroups[] = {
    {"operators", 7},
    {"stored layer", 8},
    {"smooth layer and pixel size", RoughRefractionRecords},
};

// 글린트 화소 데이터의 되돌림이다(LayeredGlintProbes.rsf). UV는 64로 나눈 나머지다.
constexpr float ExpectedGlintPacking[][TableRecordWords] = {
    {0.5f, 1.25f, 63.5f, 12.0f}, {0.01f, -0.002f, 0.003f, 0.02f}, {0.6f, 0.2f, 1.0f, 0.0f}};

constexpr uint32 GlintPackingRecords =
    static_cast<uint32>(sizeof(ExpectedGlintPacking) / sizeof(ExpectedGlintPacking[0]));

constexpr TableGroup GlintPackingGroups[] = {
    {"density and coordinates", 1},
    {"derivatives", 2},
    {"following closure", GlintPackingRecords},
};

constexpr float GlintPackingTolerance = 2.0e-5f;

// 사례마다 g의 평균은 비율과 같고 분산은 조각 수가 정한다(표본 4096개의 오차까지 본다).
constexpr float ExpectedGlintDistributions[][TableRecordWords] = {
    {1.0f, 1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f, 0.0f},
    {1.0f, 1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f, 0.0f},
    {1.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}};

constexpr uint32 GlintDistributionRecords =
    static_cast<uint32>(sizeof(ExpectedGlintDistributions) / sizeof(ExpectedGlintDistributions[0]));

constexpr TableGroup GlintDistributionGroups[] = {
    {"footprint sizes", 4},
    {"stretched footprints", 6},
    {"smooth and empty", GlintDistributionRecords},
};

constexpr float GlintDistributionTolerance = 0.06f;

// specular profile 화소 데이터의 되돌림이다(LayeredSpecularProfileProbes.rsf). 단어 수는 글린트만
// 있는 closure보다 하나 많다.
constexpr float ExpectedSpecularProfilePacking[][TableRecordWords] = {{37.0f, 0.5f, 13.0f, 0.0f},
                                                                      {0.6f, 0.2f, 1.0f, 0.0f}};

constexpr uint32 SpecularProfilePackingRecords = static_cast<uint32>(
    sizeof(ExpectedSpecularProfilePacking) / sizeof(ExpectedSpecularProfilePacking[0]));

constexpr TableGroup SpecularProfilePackingGroups[] = {
    {"profile row", 1},
    {"following closure", SpecularProfilePackingRecords},
};

// 찾는 각도 둘과 표 번호다. 넘는 자리는 첫·마지막 텍셀의 가운데(0.5 / 64, 63.5 / 64)다.
constexpr float ExpectedSpecularProfileLookups[][TableRecordWords] = {
    {0.25f, 0.75f, 0.0f, 0.0f},
    {0.1f, 0.9f, 0.0f, 0.0f},
    {0.3f, 0.6f, 1.0f, 0.0f},
    {0.0078125f, 0.9921875f, 0.0f, 0.0f}};

constexpr uint32 SpecularProfileLookupRecords = static_cast<uint32>(
    sizeof(ExpectedSpecularProfileLookups) / sizeof(ExpectedSpecularProfileLookups[0]));

constexpr TableGroup SpecularProfileLookupGroups[] = {
    {"direct light angles", 2},
    {"environment row", 3},
    {"table edges", SpecularProfileLookupRecords},
};

constexpr float SpecularProfileLookupTolerance = 1.0e-4f;

// 경로 추적의 유리다. 방향은 Snell의 법칙, 유리판은 판 안에서 되풀이하는 빛을 하나씩 더한 값,
// 매질은 지수 감쇠의 적분이다. 거친 유리의 두 줄은 고른 방향의 평균과 확률의 적분의 차라 0이다.
constexpr float ExpectedPathTracingGlass[][TableRecordWords] = {
    {-0.5333333f, 0.0000000f, -0.8459052f, 1.0000000f},
    {-0.6538348f, 0.0000000f, -0.7566373f, 1.0000000f},
    {-0.8000000f, 0.0000000f, 0.6000000f, 0.0000000f},
    {0.0498304f, 0.0408195f, 1.0000000f, 0.0253125f},
    {0.0000000f, 0.0000000f, 0.0000000f, 0.0000000f},
    {0.0000000f, 0.0000000f, 0.0000000f, 0.0000000f},
    {0.0698986f, 0.0492197f, 0.0414747f, 0.0000000f},
    {0.8305163f, 0.4609844f, 0.1843318f, 0.0000000f},
    {0.1169492f, 0.0810939f, 0.0711749f, 0.0000000f},
    {0.7630829f, 0.3703998f, 0.1204890f, 0.3464102f},
    {0.3541224f, 0.3160603f, 0.2294788f, 0.0000000f},
    {0.6065307f, 0.3678794f, 0.0820850f, 0.0000000f},
    {0.6000000f, -0.3000000f, 0.7957747f, 0.0124340f},
    {0.9540807f, 0.7492434f, 0.7619172f, 0.0000000f},
};

constexpr uint32 PathTracingGlassRecords =
    static_cast<uint32>(sizeof(ExpectedPathTracingGlass) / sizeof(ExpectedPathTracingGlass[0]));

constexpr TableGroup PathTracingGlassGroups[] = {
    {"smooth directions", 3, 1.0e-3f},
    {"Fresnel", 4},
    {"rough sampling matches its density", 6, 5.0e-3f},
    {"thin slab", 10},
    {"medium distances", 12, 1.0e-3f},
    {"phase function", 13, 1.0e-3f},
    {"rough glass energy", PathTracingGlassRecords, 4.0e-3f},
};

// 경로 추적의 셰이딩 모델이다. 값은 모두 오차라 0이다: 모델마다 고른 방향의 평균과 확률의 적분의
// 차, 그 방향으로 구한 빛과 적분의 차. 다음 두 줄은 세부 기록을 왕복한 뒤 형식의 정밀도를 넘는
// 오차다. 마지막 셋은 흰 표면이 되비추는 빛의 합에서 1을 뺀 것이다.
constexpr uint32 PathTracingModelDensityRecords = 18;
constexpr uint32 PathTracingModelDetailRecords = PathTracingModelDensityRecords + 2;
constexpr uint32 PathTracingModelRecords = PathTracingModelDetailRecords + 3;
constexpr float ExpectedPathTracingModels[PathTracingModelRecords][TableRecordWords] = {};

constexpr TableGroup PathTracingModelGroups[] = {
    {"sampling matches its density", PathTracingModelDensityRecords, 2.0e-3f},
    {"detail record round trip", PathTracingModelDetailRecords, 1.0e-4f},
    {"white surfaces keep their energy", PathTracingModelRecords, 4.0e-3f},
};

// 경로 추적이 표면 아래를 걷는 계산이다. 걸음 하나의 식은 셰이더가 구한 답과의 차이이고, 걷기
// 전체는 따로 구한 기준값과의 차이다(PathTracingWalkProbes.rsf).
constexpr uint32 PathTracingWalkStepRecords = 4;
constexpr uint32 PathTracingWalkRecords = 12;
constexpr float ExpectedPathTracingWalk[PathTracingWalkRecords][TableRecordWords] = {};

constexpr TableGroup PathTracingWalkGroups[] = {
    {"steps match their density", PathTracingWalkStepRecords, 1.0e-3f},
    {"walks match the reference", PathTracingWalkRecords, 1.0e-2f},
};

// 경로 추적이 안개와 대기를 걷는 계산이다. 셰이더가 잘게 나눈 합과의 차이다
// (PathTracingVolumeProbes.rsf). 걷기의 표준오차는 0.001쯤이다.
constexpr uint32 PathTracingVolumeDepthRecords = 3;
constexpr uint32 PathTracingVolumeWalkRecords = 9;
constexpr uint32 PathTracingVolumePhaseRecords = 11;
constexpr uint32 PathTracingVolumeRecords = 15;
constexpr float ExpectedPathTracingVolume[PathTracingVolumeRecords][TableRecordWords] = {};

constexpr TableGroup PathTracingVolumeGroups[] = {
    {"depths match fine sums", PathTracingVolumeDepthRecords, 5.0e-4f},
    {"walks match the integrals", PathTracingVolumeWalkRecords, 6.0e-3f},
    {"phase sampling matches its density", PathTracingVolumePhaseRecords, 1.0e-3f},
    {"held volumes cover their share", PathTracingVolumeRecords, 6.0e-3f},
};

// 경로 추적이 이질 볼륨의 격자를 걷는 계산이다. 셰이더가 잘게 나눈 적분과의 차이다
// (PathTracingVoxelGridProbes.rsf). 표준오차는 0.0015쯤이다.
constexpr uint32 PathTracingVoxelGridRecords = 24;
constexpr float ExpectedPathTracingVoxelGrid[PathTracingVoxelGridRecords][TableRecordWords] = {};

constexpr TableGroup PathTracingVoxelGridGroups[] = {
    {"walks match the integrals", PathTracingVoxelGridRecords, 7.0e-3f},
};

// 경로 추적이 구름을 걷는 계산과 구름이 섞인 위상 함수다. 셰이더가 잘게 나눈 적분과의 차이다
// (PathTracingCloudProbes.rsf). 표준오차는 0.0015쯤이다.
constexpr uint32 PathTracingCloudWalkRecords = 24;
constexpr uint32 PathTracingCloudRecords = 27;
constexpr float ExpectedPathTracingCloud[PathTracingCloudRecords][TableRecordWords] = {};

constexpr TableGroup PathTracingCloudGroups[] = {
    {"walks match the integrals", PathTracingCloudWalkRecords, 7.0e-3f},
    {"phase sampling matches its density", PathTracingCloudRecords, 4.0e-3f},
};

// 경로 추적이 광선 위에서 국소 광원을 고르는 계산과 볼륨 조명 lobe, 구름 층의 아래쪽 구다. 셰이더가
// 잘게 나눈 적분과의 차이다(PathTracingSegmentProbes.rsf).
constexpr uint32 PathTracingSegmentRays = 16;
constexpr uint32 PathTracingSegmentLobes = 22;
constexpr uint32 PathTracingSegmentRecords = 24;
constexpr float ExpectedPathTracingSegment[PathTracingSegmentRecords][TableRecordWords] = {};

constexpr TableGroup PathTracingSegmentGroups[] = {
    {"lights along rays match the integrals", PathTracingSegmentRays, 1.5e-3f},
    {"volume lit lobe is normalized", PathTracingSegmentLobes, 1.0e-4f},
    {"rays leave below the clouds", PathTracingSegmentRecords, 1.0e-3f},
};

// 격자의 해시와 수는 정수라 정확히 같다.
constexpr TableGroup PolyteTessellationGroups[] = {
    {"grids match the reference", PolyteTessellationGridRecords},
    {"edge factors match the reference", PolyteTessellationFactorRecords},
    {"displacement fades", PolyteTessellationLengthRecords, 1.0e-5f},
    {"displaced places invert", PolyteTessellationRecords, 5.0e-3f},
};

void CheckTable(ProbeContext& context, const ProbeTable& table,
                const Array<uint32>& words) noexcept {
    uint32 record = 0;
    for (const TableGroup& group : table.groups) {
        const float tolerance = group.tolerance > 0.0f ? group.tolerance : table.tolerance;
        float worst = 0.0f;
        uint32 worstRecord = record;
        uint32 worstLane = 0;
        for (; record < group.end; ++record) {
            for (uint32 lane = 0; lane < TableRecordWords; ++lane) {
                const usize word = static_cast<usize>(record) * TableRecordWords + lane;
                const float value = BitsToFloat(words[word]);
                const float error = math::Abs(value - table.expected[record][lane]);
                // NaN도 가장 큰 오차로 센다.
                if (!(error <= worst)) {
                    worst = error;
                    worstRecord = record;
                    worstLane = lane;
                }
            }
        }

        char label[96];
        char detail[160];
        const usize worstWord = static_cast<usize>(worstRecord) * TableRecordWords + worstLane;
        snprintf(label, sizeof(label), "%s %s", table.name, group.name);
        snprintf(detail, sizeof(detail),
                 "worst error %.6f in record %u lane %u (got %.6f, expected %.6f, limit %.6f)",
                 static_cast<double>(worst), worstRecord, worstLane,
                 static_cast<double>(BitsToFloat(words[worstWord])),
                 static_cast<double>(table.expected[worstRecord][worstLane]),
                 static_cast<double>(tolerance));
        ReportProbe(context, label, worst <= tolerance, detail);
    }
}

// 읽기 전용 Buffer<uint>와 그 view를 만든다.
bool CreateWords(Device& device, Span<const uint32> words, StorageBuffer& out) noexcept {
    BufferDesc desc;
    desc.size = words.Size() * sizeof(uint32);
    desc.usage = BufferUsage::ShaderRead;
    auto buffer =
        device.CreateBuffer(desc, Span<const uint8>(reinterpret_cast<const uint8*>(words.Data()),
                                                    words.Size() * sizeof(uint32)));
    if (!buffer) {
        return false;
    }

    out.buffer = buffer.Value();
    BufferViewDesc view;
    view.format = PixelFormat::R32Uint;
    auto created = device.CreateBufferView(out.buffer, view);
    if (!created) {
        return false;
    }

    out.view = created.Value();
    return true;
}

void RunTable(ProbeContext& context, Device& device, const ProbeTable& table) noexcept {
    // 경로 추적이 도는 장치에만 있는 셰이더다.
    if ((table.type->requiredFeatures & shader::ShaderFeatureRayQuery) != 0 &&
        !device.Caps().features.rayQuery) {
        printf("    [SKIP] %s: the device has no ray queries\n", table.name);
        return;
    }

    auto pipeline = ComputePipeline(device, *table.type, 0, "ProbeRecords",
                                    table.words.IsEmpty() ? StringView() : "ProbeWords");
    if (!pipeline) {
        ReportProbe(context, table.name, false, "pipeline creation failed");
        PrintDeviceError(device);
        return;
    }

    constexpr uint32 RecordBytes = TableRecordWords * sizeof(uint32);
    StorageBuffer records;
    StorageBuffer inputs;
    Array<uint32> words(context.allocator);
    bool ok = CreateStorage(device, context.allocator, table.records * RecordBytes, RecordBytes,
                            false, records) &&
              (table.words.IsEmpty() || CreateWords(device, table.words, inputs));
    auto frame = ok ? device.BeginPass(PassDesc{})
                    : Result<CommandContext*>::Failure(ErrorCode::OutOfMemory);
    if (frame) {
        ProbeConstants constants;
        constants.parameters.x = 1.0f;
        CommandContext& commands = *frame.Value();
        commands.SetPipeline(pipeline.Value());
        commands.SetWritableBufferView(0, records.view);
        if (!table.words.IsEmpty()) {
            commands.SetBufferView(0, inputs.view);
        }

        ok = commands.SetDrawConstants(ConstantBytes(constants)).IsOk();
        commands.Dispatch(1);
        ok = device.EndFrame().IsOk() && ok &&
             ReadWords(device, records.buffer, words,
                       static_cast<usize>(table.records) * TableRecordWords);
    } else {
        ok = false;
    }

    Release(device, inputs);
    Release(device, records);
    device.Retire(pipeline.Value());
    if (!ok) {
        ReportProbe(context, table.name, false, "dispatch or readback failed");
        PrintDeviceError(device);
        return;
    }

    CheckTable(context, table, words);
}

} // namespace

void RunLayeredTableProbes(ProbeContext& context, Device& device) noexcept {
    float expectedTessellation[PolyteTessellationRecords][TableRecordWords] = {};
    Array<uint32> patchTable(context.allocator);
    if (!render::BuildPolytePatchTable(patchTable)) {
        ReportProbe(context, "Polyte.Tessellation", false, "the patch table could not be built");
        return;
    }

    FillExpectedPolyteTessellation(patchTable.View(), expectedTessellation);
    const ProbeTable tables[] = {
        {"LayeredSurface.Operators", &shaders::LayeredOperatorProbe, ExpectedOperators,
         OperatorRecords, Span<const TableGroup>(OperatorGroups), OperatorTolerance},
        {"LayeredSurface.Conversion", &shaders::LayeredConversionProbe, ExpectedConversions,
         ConversionRecords, Span<const TableGroup>(ConversionGroups), ConversionTolerance},
        {"LayeredSurface.Closure", &shaders::LayeredClosureProbe, ExpectedClosures, ClosureRecords,
         Span<const TableGroup>(ClosureGroups), ConversionTolerance},
        {"LayeredSurface.Export", &shaders::LayeredExportProbe, ExpectedExports, ExportRecords,
         Span<const TableGroup>(ExportGroups), ConversionTolerance},
        {"LayeredSurface.Decal", &shaders::LayeredDecalProbe, ExpectedDecals, DecalRecords,
         Span<const TableGroup>(DecalGroups), ConversionTolerance},
        {"LayeredSurface.Scatter", &shaders::LayeredScatterProbe, ExpectedScatters, ScatterRecords,
         Span<const TableGroup>(ScatterGroups), ConversionTolerance},
        {"LayeredSurface.RoughRefraction", &shaders::LayeredRoughRefractionProbe,
         ExpectedRoughRefractions, RoughRefractionRecords,
         Span<const TableGroup>(RoughRefractionGroups), OperatorTolerance},
        {"LayeredSurface.GlintPacking", &shaders::LayeredGlintPackingProbe, ExpectedGlintPacking,
         GlintPackingRecords, Span<const TableGroup>(GlintPackingGroups), GlintPackingTolerance},
        {"LayeredSurface.GlintDistribution", &shaders::LayeredGlintDistributionProbe,
         ExpectedGlintDistributions, GlintDistributionRecords,
         Span<const TableGroup>(GlintDistributionGroups), GlintDistributionTolerance},
        {"LayeredSurface.SpecularProfilePacking", &shaders::LayeredSpecularProfilePackingProbe,
         ExpectedSpecularProfilePacking, SpecularProfilePackingRecords,
         Span<const TableGroup>(SpecularProfilePackingGroups), GlintPackingTolerance},
        {"LayeredSurface.SpecularProfileLookup", &shaders::LayeredSpecularProfileLookupProbe,
         ExpectedSpecularProfileLookups, SpecularProfileLookupRecords,
         Span<const TableGroup>(SpecularProfileLookupGroups), SpecularProfileLookupTolerance},
        {"PathTracing.Glass", &shaders::PathTracingGlassProbe, ExpectedPathTracingGlass,
         PathTracingGlassRecords, Span<const TableGroup>(PathTracingGlassGroups),
         OperatorTolerance},
        {"PathTracing.Models", &shaders::PathTracingModelProbe, ExpectedPathTracingModels,
         PathTracingModelRecords, Span<const TableGroup>(PathTracingModelGroups),
         OperatorTolerance},
        {"PathTracing.Walk", &shaders::PathTracingWalkProbe, ExpectedPathTracingWalk,
         PathTracingWalkRecords, Span<const TableGroup>(PathTracingWalkGroups), OperatorTolerance},
        {"PathTracing.Volumes", &shaders::PathTracingVolumeProbe, ExpectedPathTracingVolume,
         PathTracingVolumeRecords, Span<const TableGroup>(PathTracingVolumeGroups),
         OperatorTolerance},
        {"PathTracing.VoxelGrid", &shaders::PathTracingVoxelGridProbe, ExpectedPathTracingVoxelGrid,
         PathTracingVoxelGridRecords, Span<const TableGroup>(PathTracingVoxelGridGroups),
         OperatorTolerance},
        {"PathTracing.Clouds", &shaders::PathTracingCloudProbe, ExpectedPathTracingCloud,
         PathTracingCloudRecords, Span<const TableGroup>(PathTracingCloudGroups),
         OperatorTolerance},
        {"PathTracing.Segments", &shaders::PathTracingSegmentProbe, ExpectedPathTracingSegment,
         PathTracingSegmentRecords, Span<const TableGroup>(PathTracingSegmentGroups),
         OperatorTolerance},
        {"Polyte.Tessellation", &shaders::PolyteTessellationProbe, expectedTessellation,
         PolyteTessellationRecords, Span<const TableGroup>(PolyteTessellationGroups),
         OperatorTolerance, patchTable.View()}};
    for (const ProbeTable& table : tables) {
        RunTable(context, device, table);
    }
}

} // namespace sandbox::engine_shaders
