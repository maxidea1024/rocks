#include "BakeMaterialWarpHarness.h"
#include "../../MaterialCompiler/Tests/MaterialSupplyStubs.h"
#include "../../ShaderCompiler/Tests/ShaderManagerTestSupport.h"
#include "../Private/Material/BakeCloudSupply.h"
#include "../Private/Material/BakeContextTable.h"
#include "../Private/Material/BakeMaterialEvaluator.h"
#include "BakeMaterialTestConstants.h"
#include "BakeMaterialTestInputs.h"
#include "BakeMaterialWarpCaseBuilder.h"
#include "BakeMaterialWarpSupply.h"
#include "BakeMaterialWarpTexture.h"

#include <Core/Move.h>
#include <D3D12Graphics/D3D12Device.h>
#include <Graphics/Device.h>
#include <Graphics/ShaderBindings.h>
#include <MaterialCompiler/MaterialGeneratedSource.h>
#include <MaterialCompiler/MaterialIrBuilder.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialSchema/MaterialBindingNames.h>
#include <MaterialSchema/MaterialContextFeature.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <PinnedWarp/PinnedWarp.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <RenderBase/NoiseTextures.h>
#include <Renderer/RenderView.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCompiler/ShaderCompileManager.h>
#include <ShaderCompiler/ShaderCompileOptions.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <stdio.h>

namespace rocks::bake_material_warp {

namespace warp_harness_file {

namespace manager_test = rocks::shader_manager_test;

// pass 셰이더 폴더(저장소 뿌리 기준)·가상 루트·엔트리다.
constexpr char PassFolder[] = "Engine/Source/Developer/Ignis/Tests/Shaders";
constexpr char PassRoot[] = "/Plugin/IgnisTests";
constexpr char PassEntry[] = "/Plugin/IgnisTests/IgnisMaterialEvalPass.rsf";
constexpr char CloudPassEntry[] = "/Plugin/IgnisTests/IgnisCloudEvalPass.rsf";
constexpr char VertexEntry[] = "IgnisEvalVertex";
constexpr char PixelEntry[] = "IgnisEvalPixel";
// 호스트 D3D12 형식이다(SM6 — 14.9.7절 "실행").
constexpr StringView D3D12FormatId = "D3D12_SM6";
// 실패 원문 폴더다(작업 디렉터리 기준).
constexpr char FailureFolder[] = "out/IgnisWarpFailures";
// 자원 이름이다(pass 셰이더와 같다).
constexpr StringView PixelBufferName = "ignisEvalPixels";
constexpr StringView ConstantsName = "IgnisEvalConstants";
constexpr StringView ViewConstantsName = "View";
constexpr StringView NoiseGradientName = "ignisEvalPerlinNoiseGradient";
constexpr StringView Noise3DName = "ignisEvalPerlinNoise3D";
// 공급 표지 꼬리와 정의다(14.9.2절 IG4a2c "pass 셰이더").
constexpr StringView VertexFeatureTail = "VERTEX";
constexpr StringView ViewFeatureTail = "VIEW";
constexpr shader::ShaderDefine BufferModeDefines[] = {{"MATERIAL_SUPPLY_VERTEX", "1"},
                                                      {"MATERIAL_SUPPLY_VIEW", "1"},
                                                      {"IGNIS_EVAL_TEXCOORD_SOURCE", "0"}};
constexpr shader::ShaderDefine InterpolatedModeDefines[] = {{"MATERIAL_SUPPLY_VERTEX", "1"},
                                                            {"MATERIAL_SUPPLY_VIEW", "1"},
                                                            {"IGNIS_EVAL_TEXCOORD_SOURCE", "1"}};
// WarpCase::forcesTextureMip인 경우의 정의다.
constexpr shader::ShaderDefine ForcedMipModeDefines[] = {{"MATERIAL_SUPPLY_VERTEX", "1"},
                                                         {"MATERIAL_SUPPLY_VIEW", "1"},
                                                         {"IGNIS_EVAL_TEXCOORD_SOURCE", "0"},
                                                         {"MATERIAL_FORCE_TEXTURE_MIP", "1"}};
// 구름 pass가 include하는 생성 파라미터 원문이다(GpuSceneRead.rsh).
constexpr shader::ShaderParameterLayout CloudPassLayouts[] = {
    shader::ShaderParameterLayoutOf<render::ViewConstants>(),
    shader::ShaderParameterLayoutOf<render::MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<render::MeshDrawConstants>()};
// pass 함수를 pass가 직접 정의하는 문맥 값이다(stub에서 뺀다).
constexpr StringView PassDefinedContexts[] = {"TexCoord"};
// 캔버스 정점 수(삼각형 둘)다.
constexpr uint32 CanvasVertices = WarpTriangles * WarpTriangleCorners;
// 타깃 둘(결과·덮기)이다.
constexpr uint32 TargetCount = 2;
constexpr uint32 ResultTarget = 0;
constexpr uint32 CoverageTarget = 1;
constexpr uint32 TargetBytes = WarpPixelCount * WarpPreviewComponents * sizeof(float);
// 픽셀 버퍼 원소(float4) byte와 cbuffer byte다.
constexpr uint32 PixelElementBytes = WarpSlotFloats * sizeof(float);
constexpr uint32 PixelBufferBytes = WarpPixelCount * WarpPixelFloats * sizeof(float);
constexpr uint32 ConstantBytes = WarpConstantFloats * sizeof(float);
// 경우 모듈의 결과 칸 수다(Preview + 경우가 더한 결과).
constexpr uint32 MaxResults = 16;
// 경우 하나에서 찍는 불일치 줄 수다.
constexpr uint32 MismatchReportLimit = 4;
// 텍셀 중심 오프셋이다(u = (x + 0.5) / 8).
constexpr float TexelCenter = 0.5f;
// 0에서 먼 쪽 반올림의 반 칸이다(정수 경우 입력을 정수로 맞춘다).
constexpr float RoundingHalf = 0.5f;
// 상수 블록 이름 버퍼의 byte 수다("MaterialCollection" + 10진 번호 + NUL).
constexpr usize MaterialBlockNameBytes = 48;
// 그리는 셰이더 단계 수(정점·픽셀)다.
constexpr uint32 StageCount = 2;
// 머티리얼 텍스처 샘플러 slot의 공유 이름과 주소 방식이다.
struct SharedSamplerName {
    StringView name;
    graphics::AddressMode address = graphics::AddressMode::Wrap;
};

constexpr SharedSamplerName SharedSamplers[] = {
    {material::SharedWrapSamplerName, graphics::AddressMode::Wrap},
    {material::SharedClampSamplerName, graphics::AddressMode::Clamp}};
// 의사 난수 섞기 상수다(32 bit 정수 hash — splitmix 계열).
constexpr uint32 HashPixelPrime = 0x9E3779B1u;
constexpr uint32 HashSlotPrime = 0x85EBCA77u;
constexpr uint32 HashMixA = 0x7FEB352Du;
constexpr uint32 HashMixB = 0x846CA68Bu;
constexpr uint32 HashShiftA = 16;
constexpr uint32 HashShiftB = 15;
constexpr uint32 FnvOffset = 0x811C9DC5u;
constexpr uint32 FnvPrime = 0x01000193u;
// 24 bit 의사 난수를 [0, 1)로 바꾸는 값이다.
constexpr uint32 UnitShift = 8;
constexpr float UnitScale = 1.0f / 16777216.0f;
// 기본 정점 색·world 위치 offset 식의 값이다.
constexpr float DefaultColorBlue = 0.5f;
constexpr float DefaultWorldStep = 1.25f;
constexpr float DefaultWorldBase = -40.0f;
constexpr float DefaultWorldY = 3.5f;
constexpr float DefaultWorldZ = -2.25f;
// float 분류다(IGD50 — 비정규 수와 ±0은 같은 분류).
constexpr uint32 FloatExponentMask = 0x7F800000u;
constexpr uint32 FloatMantissaMask = 0x007FFFFFu;
constexpr uint32 FloatSignMask = 0x80000000u;
constexpr uint32 FloatMantissaBits = 23;
constexpr float SmallestNormal = 1.17549435e-38f;

uint32 Mix(uint32 value) noexcept {
    value ^= value >> HashShiftA;
    value *= HashMixA;
    value ^= value >> HashShiftB;
    value *= HashMixB;
    value ^= value >> HashShiftA;
    return value;
}

uint32 NameSeed(StringView name) noexcept {
    uint32 hash = FnvOffset;
    for (usize at = 0; at < name.ByteCount(); ++at) {
        hash = (hash ^ static_cast<uint8>(name.Data()[at])) * FnvPrime;
    }

    return hash;
}

float Unit(uint32 seed, uint32 pixel, uint32 slot) noexcept {
    const uint32 hash = Mix(seed ^ Mix(pixel * HashPixelPrime) ^ Mix(slot * HashSlotPrime));
    return static_cast<float>(hash >> UnitShift) * UnitScale;
}

float RoundToInteger(float value) noexcept {
    const float shifted = value < 0.0f ? value - RoundingHalf : value + RoundingHalf;
    return static_cast<float>(static_cast<int64>(shifted));
}

// float 분류다(0 = 유한 정규, 1 = 0·비정규, 2 = +inf, 3 = −inf, 4 = NaN).
enum FloatClass : uint32 {
    FiniteClass = 0,
    ZeroClass = 1,
    PositiveInfinityClass = 2,
    NegativeInfinityClass = 3,
    NanClass = 4
};

FloatClass ClassOf(float value) noexcept {
    const uint32 bits = bake_material_test::Bits(value);
    if ((bits & FloatExponentMask) == FloatExponentMask) {
        if ((bits & FloatMantissaMask) != 0) {
            return NanClass;
        }

        return (bits & FloatSignMask) != 0 ? NegativeInfinityClass : PositiveInfinityClass;
    }

    return (bits & FloatExponentMask) == 0 ? ZeroClass : FiniteClass;
}

// value 크기의 float 한 칸이다(정규 수 아래는 최소 정규 수의 칸).
float UlpOf(float value) noexcept {
    const float magnitude = value < 0.0f ? -value : value;
    const float base = magnitude < SmallestNormal ? SmallestNormal : magnitude;
    const uint32 exponent =
        (bake_material_test::Bits(base) & FloatExponentMask) >> FloatMantissaBits;
    // 지수 e의 한 칸은 2^(e − 150)이다: e > 23이면 정규 수 지수 e − 23, 아니면 비정규 수 bit
    // 1 << (e − 1)이다.
    const uint32 ulpBits = exponent > FloatMantissaBits
                               ? (exponent - FloatMantissaBits) << FloatMantissaBits
                               : 1u << (exponent - 1);
    return bake_material_test::FloatOf(ulpBits);
}

bool Matches(float cpu, float gpu, const WarpTolerance& tolerance) noexcept {
    if (bake_material_test::Bits(cpu) == bake_material_test::Bits(gpu)) {
        return true;
    }

    const FloatClass cpuClass = ClassOf(cpu);
    const FloatClass gpuClass = ClassOf(gpu);
    if (cpuClass != FiniteClass || gpuClass != FiniteClass) {
        // 특수값은 분류로 본다(0·비정규 수끼리는 같다). 유한 값과 0 사이는 오차로 본다.
        const bool finitePair = (cpuClass == FiniteClass || cpuClass == ZeroClass) &&
                                (gpuClass == FiniteClass || gpuClass == ZeroClass);
        if (!finitePair) {
            return cpuClass == gpuClass;
        }

        if (cpuClass == ZeroClass && gpuClass == ZeroClass) {
            return true;
        }
    }

    const float difference = cpu > gpu ? cpu - gpu : gpu - cpu;
    return difference <= tolerance.absolute + static_cast<float>(tolerance.ulps) * UlpOf(cpu);
}

// 특수값 분류가 다르고(한쪽 이상이 NaN·inf) 그 (경우, 픽셀)이 기록 목록에 있는가다(14.9.7절 "허용
// 오차" — 목록에 없는 분류 차이만 실패).
bool IsRecordedClassDifference(StringView name, uint32 pixel, float cpu, float gpu) noexcept {
    const FloatClass cpuClass = ClassOf(cpu);
    const FloatClass gpuClass = ClassOf(gpu);
    if (cpuClass == gpuClass || (cpuClass <= ZeroClass && gpuClass <= ZeroClass)) {
        return false;
    }

    for (const WarpClassDifference& difference : WarpKnownClassDifferences()) {
        if (difference.pixel == pixel && difference.caseName == name) {
            return true;
        }
    }

    return false;
}

// texel (x, y)를 가진 삼각형이다(14.9.2절 top-left — u 칸 i ≥ v 칸 j면 T0).
uint32 OwnerOf(uint32 x, uint32 y) noexcept {
    return x >= y ? 0u : 1u;
}

bool FailureFolderPath(char (&folder)[manager_test::ManagerPathBytes], usize& bytes) noexcept {
    char working[manager_test::ManagerPathBytes];
    usize workingBytes = 0;
    if (!platform::GetStandardDirectory(platform::StandardDirectory::Working, working,
                                        sizeof(working), workingBytes)) {
        return false;
    }

    const int written = snprintf(folder, sizeof(folder), "%.*s/%s", static_cast<int>(workingBytes),
                                 working, FailureFolder);
    if (written <= 0 || static_cast<usize>(written) >= sizeof(folder)) {
        return false;
    }

    bytes = static_cast<usize>(written);
    return true;
}

void ClearFailures() noexcept {
    char folder[manager_test::ManagerPathBytes];
    usize bytes = 0;
    if (!FailureFolderPath(folder, bytes)) {
        return;
    }

    const platform::FileStatus removed =
        platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), folder, bytes);
    if (!removed && removed.code != platform::FileCode::NotFound) {
        fprintf(stderr, "    cannot clear %s\n", folder);
    }
}

// 실패 경우의 원문을 out/IgnisWarpFailures/<name>.rsh에 쓴다.
void DumpFailure(StringView name, StringView text) noexcept {
    char folder[manager_test::ManagerPathBytes];
    char path[manager_test::ManagerPathBytes];
    usize folderBytes = 0;
    const bool named = FailureFolderPath(folder, folderBytes);
    const int pathBytes = named ? snprintf(path, sizeof(path), "%s/%.*s.rsh", folder,
                                           static_cast<int>(name.ByteCount()), name.Data())
                                : 0;
    if (!named || pathBytes <= 0 || static_cast<usize>(pathBytes) >= sizeof(path)) {
        fprintf(stderr, "    source not written: path too long\n");
        return;
    }

    platform::File file;
    if (!platform::MakeDirectoryTree(platform::PhysicalFileSystem(), folder, folderBytes) ||
        !file.Open(path, platform::FileOpenMode::CreateAlways)) {
        fprintf(stderr, "    source not written: cannot create %s\n", path);
        return;
    }

    const platform::FileTransfer written = file.WriteAll(text.Data(), text.ByteCount());
    const platform::FileStatus closed = file.Close();
    if (written.status && closed) {
        fprintf(stderr, "    source: %s\n", path);
    } else {
        fprintf(stderr, "    source not written: %s\n", path);
    }
}

const char* ModeName(uint32 mode) noexcept {
    return mode == WarpInterpolatedMode ? "interpolated" : "buffer";
}

// 생성 원문이 선언하는 상수 블록 하나다(반사 이름과 장치 버퍼).
struct MaterialBlock {
    char name[MaterialBlockNameBytes] = {};
    graphics::ConstantBufferHandle buffer;
};

bool AddMaterialBlock(graphics::Device& device, const MaterialBlock& named,
                      Span<const float> floats, Array<MaterialBlock>& blocks) noexcept {
    auto created =
        device.CreateConstantBuffer(graphics::ConstantBufferLifetime::SingleFrame,
                                    Span<const uint8>(reinterpret_cast<const uint8*>(floats.Data()),
                                                      floats.Size() * sizeof(float)));
    if (!created) {
        return false;
    }

    MaterialBlock block = named;
    block.buffer = created.Value();
    if (!blocks.TryPushBack(block)) {
        device.Retire(created.Value());
        return false;
    }

    return true;
}

// module의 상수 블록 버퍼다: MaterialConstants(있으면 — constants 그대로)와 컬렉션마다
// MaterialCollection<k>(WarpCollectionValue). 실패해도 만든 것은 blocks에 남는다(부르는 쪽이
// Retire).
bool MakeMaterialBlocks(Allocator& allocator, graphics::Device& device,
                        const material::IrModule& module, Span<const float> constants,
                        Array<MaterialBlock>& blocks) noexcept {
    if (constants.Size() > 0) {
        MaterialBlock block;
        const StringView name = material::MaterialConstantsName;
        (void)snprintf(block.name, sizeof(block.name), "%.*s", static_cast<int>(name.ByteCount()),
                       name.Data());
        if (!AddMaterialBlock(device, block, constants, blocks)) {
            return false;
        }
    }

    const Span<const material::IrCollection> collections = module.Collections();
    for (usize index = 0; index < collections.Size(); ++index) {
        Array<float> floats(allocator);
        for (uint32 vector = 0; vector < collections[index].vectors; ++vector) {
            for (uint32 component = 0; component < WarpSlotFloats; ++component) {
                if (!floats.TryPushBack(
                        WarpCollectionValue(collections[index].asset, vector, component))) {
                    return false;
                }
            }
        }

        MaterialBlock block;
        (void)snprintf(block.name, sizeof(block.name), "MaterialCollection%zu", index);
        if (!AddMaterialBlock(device, block, floats.View(), blocks)) {
            return false;
        }
    }

    return true;
}

// 구름 경우의 View 상수다: 관측 위치의 90° 정사각 view(cube 면)다.
Result<void> MakeCloudViewConstants(render::ViewConstants& out) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.cameraLocation = WarpCloudCamera;
    desc.horizontalFov = math::HalfPi<double>;
    desc.renderSize = IntVec2(WarpSide, WarpSide);
    desc.bufferSize = desc.renderSize;
    desc.outputSize = desc.renderSize;
    auto view = render::MakeRenderView(desc);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    render::FillViewConstants(view.Value(), view.Value(), 0, out);
    return Result<void>::Success();
}

} // namespace warp_harness_file

struct BakeMaterialWarpHarness::Entry {
    explicit Entry(Allocator& allocator) noexcept
        : module(allocator), constants(allocator), texels(allocator), source(allocator) {
    }

    const WarpCase* item = nullptr;
    material::IrModule module;
    material::IrValueId preview = material::NoIrValue;
    WarpInputs inputs;
    // 상수 블록 float다(CPU 공급과 GPU cbuffer가 같은 배열을 읽는다).
    Array<float> constants;
    // 경우의 텍스처 자료다(item->texture가 있을 때).
    bake_texture::BakeTexture texels;
    // 공급 stub + 생성 원문이다(/Engine/Generated/Material.rsh).
    String source;
    // 모드마다의 CPU Preview 값이다([픽셀][성분]).
    float cpu[WarpModes][WarpPixelCount][WarpPreviewComponents] = {};
    bool modes[WarpModes] = {};
};

BakeMaterialWarpHarness::BakeMaterialWarpHarness(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), stubs_(allocator) {
    using namespace warp_harness_file;
    StringBuilder<> stubs(allocator);
    stubsReady_ = material_supply_stubs::AppendMaterialSupplyStubs(stubs, PassDefinedContexts) &&
                  stubs_.TryAssign(stubs.View());
}

BakeMaterialWarpHarness::~BakeMaterialWarpHarness() noexcept = default;

usize BakeMaterialWarpHarness::ReadyCases() const noexcept {
    return entries_.Size();
}

void BakeMaterialWarpHarness::FillInputs(const WarpCase& item, WarpInputs& inputs) noexcept {
    using namespace warp_harness_file;
    const uint32 seed = NameSeed(item.name);
    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        float* values = inputs.pixels[pixel];
        for (uint32 operand = 0; operand < WarpOperands; ++operand) {
            for (uint32 component = 0; component < WarpOperandFloats; ++component) {
                const uint32 slot = operand * WarpOperandFloats + component;
                const float span = item.high[operand] - item.low[operand];
                const float value = item.low[operand] + span * Unit(seed, pixel, slot);
                values[slot] = item.integral ? RoundToInteger(value) : value;
            }
        }

        const uint32 x = pixel % WarpSide;
        const uint32 y = pixel / WarpSide;
        values[WarpVertexColorFloat] = static_cast<float>(x) / WarpSide;
        values[WarpVertexColorFloat + 1] = static_cast<float>(y) / WarpSide;
        values[WarpVertexColorFloat + 2] = DefaultColorBlue;
        values[WarpVertexColorFloat + 3] = 1.0f;
        values[WarpWorldOffsetFloat] =
            DefaultWorldBase + DefaultWorldStep * static_cast<float>(pixel);
        values[WarpWorldOffsetFloat + 1] = DefaultWorldY * static_cast<float>(x);
        values[WarpWorldOffsetFloat + 2] = DefaultWorldZ * static_cast<float>(y);
    }

    const uint32 arity = item.arity == 0 ? 1u : item.arity;
    const usize rows = item.specials.Size() / arity;
    for (usize row = 0; row < rows && row < WarpPixelCount; ++row) {
        for (uint32 operand = 0; operand < arity && operand < WarpOperands; ++operand) {
            for (uint32 component = 0; component < WarpOperandFloats; ++component) {
                inputs.pixels[row][operand * WarpOperandFloats + component] =
                    item.specials[row * arity + operand];
            }
        }
    }

    if (item.fill != nullptr) {
        item.fill(item, inputs);
    }
}

bool BakeMaterialWarpHarness::EvaluateCpu(Entry& entry, uint32 mode) noexcept {
    using namespace warp_harness_file;
    bake_material::BakeMaterialEvaluator evaluator(allocator_);
    bake_material::BakeMaterialEvaluatorOptions options;
    options.signedNormal = false;
    options.pixelTexCoordSource = mode == WarpInterpolatedMode
                                      ? bake_material::BakeMaterialTexCoordSource::Interpolated
                                      : bake_material::BakeMaterialTexCoordSource::Supply;
    const material::IrValueId roots[] = {entry.preview};
    bake_material::BakeContextTable table(allocator_);
    if (!table.Build(bake_material::BakeMaterialUse::Surface)) {
        return false;
    }

    if (auto prepared = evaluator.Prepare(entry.module, roots, table, options); !prepared) {
        fprintf(stderr, "%.*s %s: CPU Prepare failed (%s, value %u)\n",
                static_cast<int>(entry.item->name.ByteCount()), entry.item->name.Data(),
                ModeName(mode), ErrorCodeName(prepared.Error()), evaluator.FailedValue());
        return false;
    }

    BakeMaterialWarpSupply supply(entry.inputs, entry.constants.View());
    supply.SetTexture(entry.item->texture != nullptr ? &entry.texels : nullptr);
    float barycentrics[bake_material::BakeMaterialLanes * 2] = {};
    for (uint32 triangle = 0; triangle < WarpTriangles; ++triangle) {
        uint64 owned = 0;
        for (uint32 lane = 0; lane < WarpPixelCount; ++lane) {
            const uint32 x = lane % WarpSide;
            const uint32 y = lane / WarpSide;
            const float u = (static_cast<float>(x) + TexelCenter) / WarpSide;
            const float v = (static_cast<float>(y) + TexelCenter) / WarpSide;
            barycentrics[lane * 2] = triangle == 0 ? u - v : u;
            barycentrics[lane * 2 + 1] = triangle == 0 ? v : v - u;
            owned |= OwnerOf(x, y) == triangle ? uint64{1} << lane : 0;
        }

        bake_material::BakeMaterialBatch batch;
        batch.kind = bake_material::BakeMaterialBatchKind::Grid;
        batch.laneCount = bake_material::BakeMaterialLanes;
        batch.barycentrics = barycentrics;
        batch.resultLanes = owned;
        supply.SetTriangle(triangle);
        if (auto done = evaluator.Evaluate(batch, supply); !done) {
            fprintf(stderr, "%.*s %s: CPU Evaluate failed on triangle %u (%s, value %u)\n",
                    static_cast<int>(entry.item->name.ByteCount()), entry.item->name.Data(),
                    ModeName(mode), triangle, ErrorCodeName(done.Error()), evaluator.FailedValue());
            return false;
        }

        const bake_material::BakeMaterialSlot slot = evaluator.Slot(entry.preview);
        if (slot.words == nullptr || slot.width != WarpPreviewComponents) {
            fprintf(stderr, "%.*s %s: CPU Preview slot missing\n",
                    static_cast<int>(entry.item->name.ByteCount()), entry.item->name.Data(),
                    ModeName(mode));
            return false;
        }

        for (uint32 lane = 0; lane < WarpPixelCount; ++lane) {
            if ((owned & (uint64{1} << lane)) == 0) {
                continue;
            }

            for (uint32 component = 0; component < WarpPreviewComponents; ++component) {
                entry.cpu[mode][lane][component] =
                    bake_material_test::FloatOf(slot.Lane(lane)[component]);
            }
        }
    }

    entry.modes[mode] = true;
    return true;
}

bool BakeMaterialWarpHarness::EvaluateCloudCpu(Entry& entry) noexcept {
    using namespace warp_harness_file;
    const auto fail = [&entry](const char* what, ErrorCode error) noexcept {
        fprintf(stderr, "%.*s: cloud CPU %s failed (%s)\n",
                static_cast<int>(entry.item->name.ByteCount()), entry.item->name.Data(), what,
                ErrorCodeName(error));
        return false;
    };
    bake_material::BakeContextTable table(allocator_);
    if (auto built = table.Build(bake_material::BakeMaterialUse::Cloud); !built) {
        return fail("table", built.Error());
    }

    bake_material::BakeMaterialEvaluator evaluator(allocator_);
    bake_material::BakeMaterialEvaluatorOptions options;
    options.pixelTexCoordSource = bake_material::BakeMaterialTexCoordSource::Supply;
    const material::IrValueId roots[] = {entry.preview};
    if (auto prepared = evaluator.Prepare(entry.module, roots, table, options); !prepared) {
        return fail("Prepare", prepared.Error());
    }

    render::VolumetricCloudMediumPoint points[WarpPixelCount];
    Vec4 densities[WarpPixelCount];
    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        const float* values = entry.inputs.pixels[pixel];
        const float* place = values + WarpCloudPlaceFloat;
        const float* altitude = values + WarpCloudAltitudeFloat;
        const float* density = values + WarpCloudDensityFloat;
        render::VolumetricCloudMediumPoint& point = points[pixel];
        point.worldCm = WarpCloudCamera + Vec3d(place[0], place[1], place[2]);
        point.shadowDistanceCm = values[WarpCloudShadowFloat];
        point.altitudeCm = altitude[0];
        point.altitudeInLayerCm = altitude[1];
        point.normAltitude = altitude[2];
        point.skippingRadiusCm = values[WarpCloudSkippingFloat];
        densities[pixel] = Vec4(density[0], density[1], density[2], density[3]);
    }

    bake_material::BakeMaterialValues values(allocator_);
    if (auto filled = values.constants.TryAppend(entry.constants.View()); !filled) {
        return fail("constants", filled.Error());
    }

    const bake_material::BakeSupplyView view;
    bake_material::BakeCloudSupply supply(table, values, view, WarpCloudCamera);
    supply.SetPoints(points, densities);
    bake_material::BakeMaterialBatch batch;
    batch.kind = bake_material::BakeMaterialBatchKind::Vertex;
    batch.laneCount = WarpPixelCount;
    if (auto done = evaluator.Evaluate(batch, supply); !done) {
        return fail("Evaluate", done.Error());
    }

    const bake_material::BakeMaterialSlot slot = evaluator.Slot(entry.preview);
    if (slot.words == nullptr || slot.width != WarpPreviewComponents) {
        return fail("Preview", ErrorCode::NotFound);
    }

    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        for (uint32 component = 0; component < WarpPreviewComponents; ++component) {
            entry.cpu[WarpBufferMode][pixel][component] =
                bake_material_test::FloatOf(slot.Lane(pixel)[component]);
        }
    }

    entry.modes[WarpBufferMode] = true;
    return true;
}

uint32 BakeMaterialWarpHarness::Prepare(Span<const WarpCase> cases) noexcept {
    using namespace warp_harness_file;
    uint32 failures = 0;
    for (const WarpCase& item : cases) {
        const auto report = [&item](const char* what, ErrorCode error) noexcept {
            fprintf(stderr, "%.*s: %s (%s)\n", static_cast<int>(item.name.ByteCount()),
                    item.name.Data(), what, ErrorCodeName(error));
        };

        auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
        if (!made) {
            report("out of memory", made.Error());
            ++failures;
            continue;
        }

        Entry& entry = *made.Value();
        entry.item = &item;
        FillInputs(item, entry.inputs);

        // IR이다: Preview 결과(Float4)와 경우가 더한 결과(CustomizedUv·Normal).
        material::IrBuilder builder(allocator_);
        WarpCaseBuilder caseBuilder(builder);
        const material::IrValueId preview =
            item.build != nullptr ? item.build(caseBuilder, item) : material::NoIrValue;
        if (caseBuilder.Failed() || preview == material::NoIrValue ||
            caseBuilder.TypeOf(preview) != material::IrFloat(WarpPreviewComponents)) {
            report("IR assembly failed", caseBuilder.Error());
            ++failures;
            continue;
        }

        material::IrResult results[MaxResults];
        uint32 resultCount = 0;
        results[resultCount++] = material::IrResult{material::IrEntry::Preview, "Preview", preview};
        for (const material::IrResult& extra : caseBuilder.Extras()) {
            results[resultCount++] = extra;
        }

        if (auto built = material::BuildIrModule(
                builder, Span<const material::IrResult>(results, resultCount), entry.module);
            !built) {
            report("module build failed", built.Error());
            ++failures;
            continue;
        }

        for (const material::IrResult& result : entry.module.Results()) {
            if (result.entry == material::IrEntry::Preview) {
                entry.preview = result.value;
            }
        }

        // 텍스처와 그 크기다(모든 slot이 같은 텍스처다).
        Array<material::MaterialTextureExtent> extents(allocator_);
        Array<uint32> sizedTextures(allocator_);
        if (item.texture != nullptr) {
            Result<void> prepared =
                MakeWarpBakeTexture(*item.texture, NameSeed(item.name), entry.texels);
            const bool array = item.texture->kind == material::IrTextureKind::Texture2DArray;
            const material::MaterialTextureExtent extent{item.texture->sizeX, item.texture->sizeY,
                                                         array ? item.texture->layers
                                                               : item.texture->depth};
            for (usize slot = 0; prepared && slot < entry.module.Textures().Size(); ++slot) {
                prepared = extents.TryPushBack(extent);
                if (prepared) {
                    prepared = sizedTextures.TryPushBack(static_cast<uint32>(slot));
                }
            }

            if (!prepared) {
                report("texture preparation failed", prepared.Error());
                ++failures;
                continue;
            }
        }

        // 상수 블록이다(굽기와 같은 함수 — 파라미터는 모듈 기본값).
        bake_material_test::TestConstantOptions constantOptions;
        constantOptions.profileRow = item.profileRow;
        constantOptions.textures = extents.View();
        constantOptions.sizedTextures = sizedTextures.View();
        if (auto evaluated = bake_material_test::EvaluateTestConstants(
                allocator_, entry.module, constantOptions, entry.constants);
            !evaluated) {
            report("constant block evaluation failed", evaluated.Error());
            ++failures;
            continue;
        }

        // 생성 원문이다(traits tangentSpaceNormal·signedNormal 거짓 — 14.9.2절 IG4a2c "traits").
        material::MaterialTraitsDesc traits;
        traits.tangentSpaceNormal = false;
        material::MaterialGeneratedSource generated(allocator_);
        if (auto written = material::WriteMaterialSource(allocator_, entry.module, traits, Guid{},
                                                         Guid{}, generated);
            !written || !generated.succeeded) {
            report("source generation failed",
                   written ? ErrorCode::InvalidArgument : written.Error());
            for (const nodegraph::GraphDiagnostic& diagnostic : generated.diagnostics.items) {
                fprintf(stderr, "    severity %u code %u: %.*s\n",
                        static_cast<unsigned>(diagnostic.severity),
                        static_cast<unsigned>(diagnostic.code),
                        static_cast<int>(diagnostic.message.ByteCount()),
                        diagnostic.message.Data());
            }

            DumpFailure(item.name, generated.text.View());
            ++failures;
            continue;
        }

        // 구름 pass는 실제 공급을 include하므로 stub이 없다.
        if (!stubsReady_ || !entry.source.TryAssign(item.cloud ? StringView() : stubs_.View()) ||
            !entry.source.TryAppend(generated.text.View())) {
            report("out of memory", ErrorCode::OutOfMemory);
            ++failures;
            continue;
        }

        // CPU 값이다(모드마다).
        bool evaluated = item.cloud ? EvaluateCloudCpu(entry) : EvaluateCpu(entry, WarpBufferMode);
        if (item.interpolated) {
            evaluated = EvaluateCpu(entry, WarpInterpolatedMode) && evaluated;
        }

        if (!evaluated) {
            ++failures;
            continue;
        }

        if (!entries_.TryPushBack(Move(made.Value()))) {
            report("out of memory", ErrorCode::OutOfMemory);
            ++failures;
        }
    }

    return failures;
}

uint32 BakeMaterialWarpHarness::Compare(const char*& skipped) noexcept {
    using namespace warp_harness_file;
    skipped = nullptr;
    const uint64 started = platform::MonotonicNanoseconds();
    if (material::MaterialContextFeatureDefineName(material::MaterialContextFeature::Vertex) !=
            VertexFeatureTail ||
        material::MaterialContextFeatureDefineName(material::MaterialContextFeature::View) !=
            ViewFeatureTail) {
        fprintf(stderr, "supply define names changed: update BufferModeDefines\n");
        return 1;
    }

    // 시험용으로 고정한 WARP를 장치보다 먼저 올린다(14.9.4절 "고정한 WARP"). 없는 플랫폼은
    // SKIP이다.
    const warp::PinnedWarpStatus pinned = warp::LoadPinnedWarp();
    if (pinned.code == warp::PinnedWarpCode::Unsupported) {
        skipped = "there is no pinned WARP for this platform";
        return 0;
    }

    if (!pinned) {
        fprintf(stderr, "the pinned WARP %s cannot be used: %s (native %d)\n",
                warp::PinnedWarpVersion(), warp::PinnedWarpMessage(pinned.code),
                static_cast<int>(pinned.file.nativeError));
        return 1;
    }

    // 장치다(만들 수 없는 호스트는 SKIP).
    graphics::DeviceDesc deviceDesc;
    deviceDesc.preferSoftware = true;
    auto createdDevice = graphics::CreateD3D12Device(allocator_, deviceDesc);
    if (!createdDevice) {
        skipped = "the D3D12 WARP device cannot be created on this host";
        return 0;
    }

    graphics::Device& device = *createdDevice.Value();
    warp::LoadedWarp used;
    if (!warp::QueryLoadedWarp(used) || !warp::IsPinnedWarp(used)) {
        fprintf(stderr, "the device uses another WARP (%u loaded, %s); expected the pinned %s\n",
                used.count, used.path, warp::PinnedWarpVersion());
        return 1;
    }

    // 컴파일 준비다(워커·도구 저장소가 없으면 SKIP — 머티리얼 컴파일 모음 시험과 같다).
    char worker[manager_test::ManagerPathBytes];
    if (!manager_test::WorkerExecutable(worker)) {
        skipped = "ShaderCompileWorker is not next to the test executable";
        return 0;
    }

    shader_source_test::Fixture work;
    if (!work.Make("igniswarp")) {
        fprintf(stderr, "cannot make the shader work fixture\n");
        return 1;
    }

    if (!manager_test::ToolsReady(worker, work)) {
        skipped = "the shader tool store is not bootstrapped";
        return 0;
    }

    char engine[manager_test::ManagerPathBytes];
    char working[manager_test::ManagerPathBytes];
    char passes[manager_test::ManagerPathBytes];
    char workRoot[manager_test::ManagerPathBytes];
    usize workingBytes = 0;
    if (!shader_source_test::RepositoryShaderDirectory(engine, sizeof(engine)) ||
        !platform::GetStandardDirectory(platform::StandardDirectory::Working, working,
                                        sizeof(working), workingBytes)) {
        fprintf(stderr, "cannot resolve the shader directories\n");
        return 1;
    }

    const int passBytes = snprintf(passes, sizeof(passes), "%.*s/%s",
                                   static_cast<int>(workingBytes), working, PassFolder);
    const int workBytes = snprintf(workRoot, sizeof(workRoot), "%s/Work", work.Path());
    if (passBytes <= 0 || static_cast<usize>(passBytes) >= sizeof(passes) || workBytes <= 0 ||
        static_cast<usize>(workBytes) >= sizeof(workRoot)) {
        fprintf(stderr, "shader directory paths are too long\n");
        return 1;
    }

    Allocator& testAllocator = shader_source_test::TestAllocator();
    shader::ShaderSourceTree tree(testAllocator);
    manager_test::KeyEnv keys;
    auto snapshot = UniquePtr<shader::ShaderFormatSnapshot>::TryMake(testAllocator, testAllocator);
    if (!tree.Mount("/Engine", StringView(engine)) || !tree.Mount(PassRoot, StringView(passes)) ||
        !keys.registered || !snapshot ||
        !shader::LoadShaderFormatSnapshot(shader::ShaderFormatDirectory, D3D12FormatId,
                                          *snapshot.Value())) {
        fprintf(stderr, "cannot prepare the shader tree, keys or the D3D12 format\n");
        return 1;
    }

    // job이다: 경우마다 정점 하나, 모드마다 픽셀 하나다.
    struct DrawItem {
        Entry* entry = nullptr;
        uint32 mode = 0;
        usize vertexJob = 0;
        usize pixelJob = 0;
    };

    Array<shader::ShaderCompileJob> jobs(allocator_);
    Array<DrawItem> draws(allocator_);
    for (UniquePtr<Entry>& owned : entries_) {
        Entry& entry = *owned;
        shader::ShaderCompileJob job;
        job.format = snapshot.Value().Get();
        job.entryPath = StringView(entry.item->cloud ? CloudPassEntry : PassEntry);
        job.options = shader::DefaultShaderCompileOptions(snapshot.Value()->definition);
        // 머티리얼 셰이더 경고는 오류가 아니다(머티리얼 job 정책 — 경고는 진단으로 남는다).
        job.options.warningsAsErrors = false;
        job.materialSource = entry.source.View();
        job.entryPoint = StringView(VertexEntry);
        job.stage = shader::ShaderStageVertex;
        job.defines = entry.item->forcesTextureMip
                          ? Span<const shader::ShaderDefine>(ForcedMipModeDefines)
                          : Span<const shader::ShaderDefine>(BufferModeDefines);
        if (entry.item->cloud) {
            job.defines = {};
            job.parameterLayouts = CloudPassLayouts;
        }

        const usize vertexJob = jobs.Size();
        if (!jobs.TryPushBack(job)) {
            return 1;
        }

        for (uint32 mode = 0; mode < WarpModes; ++mode) {
            if (!entry.modes[mode]) {
                continue;
            }

            job.entryPoint = StringView(PixelEntry);
            job.stage = shader::ShaderStagePixel;
            if (mode == WarpInterpolatedMode) {
                job.defines = Span<const shader::ShaderDefine>(InterpolatedModeDefines);
            }

            if (!draws.TryPushBack(DrawItem{&entry, mode, vertexJob, jobs.Size()}) ||
                !jobs.TryPushBack(job)) {
                return 1;
            }
        }
    }

    printf("    WARP comparison: %zu cases, %zu draws, %zu compile jobs\n", entries_.Size(),
           draws.Size(), jobs.Size());

    shader::ShaderCompileManagerConfig config;
    config.allocator = &testAllocator;
    config.tree = &tree;
    config.reflection = keys.Reflection();
    config.workerExecutable = StringView(worker);
    config.workRoot = StringView(workRoot);
    shader::ShaderCompileManager manager(config);
    ClearFailures();
    Array<shader::ShaderCompileJobResult> results(testAllocator);
    if (!manager.Start() || !manager.Compile(jobs.View(), results) ||
        results.Size() != jobs.Size()) {
        fprintf(stderr, "the shader compile manager failed\n");
        return 1;
    }

    const uint64 compiled = platform::MonotonicNanoseconds();
    usize unsupported = 0;
    for (const shader::ShaderCompileJobResult& result : results) {
        unsupported += result.status == shader::ShaderCompileStatus::UnsupportedCapability ? 1 : 0;
    }

    if (unsupported == results.Size()) {
        skipped = "this host cannot build the D3D12 format";
        return 0;
    }

    // 장치 공용 자원이다: 타깃 둘과 noise 시스템 텍스처 둘.
    graphics::TextureHandle targets[TargetCount];
    for (graphics::TextureHandle& target : targets) {
        graphics::TextureDesc desc;
        desc.width = WarpSide;
        desc.height = WarpSide;
        desc.format = graphics::PixelFormat::RGBA32Float;
        desc.usage = graphics::TextureUsage::RenderTarget;
        auto created = device.CreateTexture(desc, {});
        if (!created) {
            fprintf(stderr, "cannot create a WARP target: %.*s\n",
                    static_cast<int>(device.LastError().ByteCount()), device.LastError().Data());
            return 1;
        }

        target = created.Value();
    }

    auto noiseGradient =
        device.CreateTexture(render::PerlinGradient2DDesc(), render::PerlinGradient2DTexels());
    auto noise3D =
        device.CreateTexture(render::PerlinGradient3DDesc(), render::PerlinGradient3DTexels());
    if (!noiseGradient || !noise3D) {
        fprintf(stderr, "cannot create the noise system textures\n");
        return 1;
    }

    render::ViewConstants cloudView;
    if (!MakeCloudViewConstants(cloudView)) {
        fprintf(stderr, "cannot make the cloud view constants\n");
        return 1;
    }

    uint32 failures = 0;
    Array<uint8> resultBytes(allocator_);
    Array<uint8> coverageBytes(allocator_);
    if (!resultBytes.TryResize(TargetBytes) || !coverageBytes.TryResize(TargetBytes)) {
        return 1;
    }

    for (const DrawItem& draw : draws) {
        Entry& entry = *draw.entry;
        const WarpCase& item = *entry.item;
        const StringView name = item.name;
        const auto fail = [&](const char* what) noexcept {
            fprintf(stderr, "%.*s %s: %s %.*s\n", static_cast<int>(name.ByteCount()), name.Data(),
                    ModeName(draw.mode), what, static_cast<int>(device.LastError().ByteCount()),
                    device.LastError().Data());
            ++failures;
        };

        // 컴파일 결과다(실패면 진단과 원문).
        const shader::ShaderCompileJobResult* stages[] = {&results[draw.vertexJob],
                                                          &results[draw.pixelJob]};
        bool compiledStages = true;
        for (const shader::ShaderCompileJobResult* result : stages) {
            if (result->status != shader::ShaderCompileStatus::Success) {
                fprintf(
                    stderr, "%.*s %s: %s\n%.*s\n", static_cast<int>(name.ByteCount()), name.Data(),
                    ModeName(draw.mode), shader::ShaderCompileStatusName(result->status),
                    static_cast<int>(result->diagnostics.ByteCount()), result->diagnostics.Data());
                compiledStages = false;
            }
        }

        if (!compiledStages) {
            DumpFailure(name, entry.source.View());
            ++failures;
            continue;
        }

        // 셰이더·layout·파이프라인이다.
        graphics::ShaderHandle shaders[StageCount];
        shader::ShaderBindingLayout layouts[StageCount] = {shader::ShaderBindingLayout(allocator_),
                                                           shader::ShaderBindingLayout(allocator_)};
        const graphics::ShaderStage deviceStages[] = {graphics::ShaderStage::Vertex,
                                                      graphics::ShaderStage::Pixel};
        bool made = true;
        for (uint32 stage = 0; stage < StageCount && made; ++stage) {
            graphics::ShaderCodeDesc code;
            code.kind = graphics::ShaderCodeKind::Dxil;
            code.stage = deviceStages[stage];
            code.code = stages[stage]->values.code.View();
            code.bindingLayout = stages[stage]->values.bindingLayout.View();
            auto shader = device.CreateShader(code);
            made =
                shader.IsOk() && static_cast<bool>(shader::DecodeShaderBindingLayout(
                                     stages[stage]->values.bindingLayout.View(), layouts[stage]));
            if (shader) {
                shaders[stage] = shader.Value();
            }
        }

        graphics::PipelineDesc pipelineDesc;
        pipelineDesc.vertexShader = shaders[0];
        pipelineDesc.pixelShader = shaders[1];
        pipelineDesc.bindings.bufferViews[0] = PixelBufferName;
        pipelineDesc.colorTargetCount = TargetCount;
        pipelineDesc.colorFormats[ResultTarget] = graphics::PixelFormat::RGBA32Float;
        pipelineDesc.colorFormats[CoverageTarget] = graphics::PixelFormat::RGBA32Float;
        auto pipeline = made
                            ? device.CreatePipeline(pipelineDesc)
                            : Result<graphics::PipelineHandle>::Failure(ErrorCode::InvalidArgument);

        // 입력 자원이다(픽셀 버퍼·view·cbuffer).
        graphics::BufferDesc bufferDesc;
        bufferDesc.size = PixelBufferBytes;
        bufferDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Structured;
        bufferDesc.stride = PixelElementBytes;
        auto buffer = device.CreateBuffer(
            bufferDesc, Span<const uint8>(reinterpret_cast<const uint8*>(entry.inputs.pixels),
                                          PixelBufferBytes));
        graphics::BufferViewDesc viewDesc;
        viewDesc.kind = graphics::BufferViewKind::Structured;
        auto view = buffer ? device.CreateBufferView(buffer.Value(), viewDesc)
                           : Result<graphics::BufferViewHandle>::Failure(buffer.Error());
        float constants[WarpConstantFloats] = {};
        for (uint32 row = 0; row < WarpTangentSide; ++row) {
            for (uint32 column = 0; column < WarpTangentSide; ++column) {
                constants[row * WarpSlotFloats + column] = entry.inputs.tangentToWorld[row][column];
            }
        }

        for (uint32 row = 0; row < WarpCameraSide; ++row) {
            for (uint32 column = 0; column < WarpCameraSide; ++column) {
                constants[(WarpTangentSide + row) * WarpSlotFloats + column] =
                    entry.inputs.cameraViewToTranslatedWorld[row][column];
            }
        }

        auto constantBuffer = device.CreateConstantBuffer(
            graphics::ConstantBufferLifetime::SingleFrame,
            Span<const uint8>(reinterpret_cast<const uint8*>(constants), ConstantBytes));

        auto viewBuffer = device.CreateConstantBuffer(
            graphics::ConstantBufferLifetime::SingleFrame,
            Span<const uint8>(reinterpret_cast<const uint8*>(&cloudView), sizeof(cloudView)));

        // 생성 원문의 상수 블록이다(materialFloats·컬렉션).
        Array<MaterialBlock> blocks(allocator_);
        const bool blocksMade =
            MakeMaterialBlocks(allocator_, device, entry.module, entry.constants.View(), blocks);

        // 경우의 텍스처다.
        graphics::TextureHandle materialTexture;
        bool textureMade = true;
        if (item.texture != nullptr) {
            auto created = CreateWarpTexture(allocator_, device, *item.texture, entry.texels);
            textureMade = created.IsOk();
            if (created) {
                materialTexture = created.Value();
            }
        }

        const auto retire = [&]() noexcept {
            if (item.texture != nullptr && textureMade) {
                device.Retire(materialTexture);
            }

            for (const graphics::ShaderHandle shader : shaders) {
                device.Retire(shader);
            }

            if (pipeline) {
                device.Retire(pipeline.Value());
            }

            if (view) {
                device.Retire(view.Value());
            }

            if (buffer) {
                device.Retire(buffer.Value());
            }

            if (constantBuffer) {
                device.Retire(constantBuffer.Value());
            }

            if (viewBuffer) {
                device.Retire(viewBuffer.Value());
            }

            for (const MaterialBlock& block : blocks) {
                device.Retire(block.buffer);
            }
        };

        if (!pipeline || !view || !constantBuffer || !viewBuffer || !blocksMade || !textureMade) {
            fail(!made ? "shader creation failed" : "pipeline or input creation failed");
            DumpFailure(name, entry.source.View());
            retire();
            continue;
        }

        // 그리기다. 쓰지 않아 DXC가 지운 자원(NotFound)은 묶지 않는다(14.9.2절 IG4a2c "묶기").
        graphics::PassDesc pass;
        pass.colorCount = TargetCount;
        for (uint32 target = 0; target < TargetCount; ++target) {
            pass.colors[target].texture = targets[target];
            pass.colors[target].clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
        }

        const uint64 ignoredBefore = device.IgnoredDraws();
        auto begun = device.BeginPass(pass);
        if (!begun) {
            fail("BeginPass failed");
            retire();
            continue;
        }

        graphics::CommandContext& commands = *begun.Value();
        commands.SetPipeline(pipeline.Value());
        commands.SetBufferView(0, view.Value());
        bool samplersSet = true;
        for (uint32 stage = 0; stage < StageCount; ++stage) {
            const shader::ShaderBindingLayout& layout = layouts[stage];
            if (auto slot = graphics::FindConstantBufferSlot(layout, ConstantsName)) {
                commands.SetConstantBuffer(deviceStages[stage], slot.Value(),
                                           constantBuffer.Value());
            }

            if (auto slot = graphics::FindConstantBufferSlot(layout, ViewConstantsName)) {
                commands.SetConstantBuffer(deviceStages[stage], slot.Value(), viewBuffer.Value());
            }

            for (const MaterialBlock& block : blocks) {
                if (auto slot = graphics::FindConstantBufferSlot(layout, StringView(block.name))) {
                    commands.SetConstantBuffer(deviceStages[stage], slot.Value(), block.buffer);
                }
            }

            for (uint32 index = 0; index < entry.module.Textures().Size(); ++index) {
                char textureName[material::MaterialTextureNameBytes];
                if (auto slot = graphics::FindTextureSlot(
                        layout, material::MaterialTextureName(index, textureName))) {
                    commands.SetTexture(deviceStages[stage], slot.Value(), materialTexture);
                }
            }

            for (const SharedSamplerName& shared : SharedSamplers) {
                if (auto slot = graphics::FindSamplerSlot(layout, shared.name)) {
                    const graphics::SamplerDesc sampler = WarpSharedSampler(shared.address);
                    samplersSet =
                        commands.SetSampler(deviceStages[stage], slot.Value(), &sampler).IsOk() &&
                        samplersSet;
                }
            }

            if (auto slot = graphics::FindTextureSlot(layout, NoiseGradientName)) {
                commands.SetTexture(deviceStages[stage], slot.Value(), noiseGradient.Value());
            }

            if (auto slot = graphics::FindTextureSlot(layout, Noise3DName)) {
                commands.SetTexture(deviceStages[stage], slot.Value(), noise3D.Value());
            }
        }

        commands.Draw(CanvasVertices);
        const bool ended = device.EndFrame().IsOk();
        const bool read = ended && samplersSet &&
                          device
                              .ReadTexture(targets[ResultTarget], 0, 0,
                                           Span<uint8>(resultBytes.Data(), resultBytes.Size()))
                              .IsOk() &&
                          device
                              .ReadTexture(targets[CoverageTarget], 0, 0,
                                           Span<uint8>(coverageBytes.Data(), coverageBytes.Size()))
                              .IsOk();
        retire();
        if (!read) {
            fail("draw or readback failed");
            continue;
        }

        // 그리기 확인이다: 무시된 그리기 없음, 64칸 모두 그 칸 번호와 가진 삼각형.
        if (device.IgnoredDraws() != ignoredBefore) {
            fail("the device ignored the draw (a binding is missing)");
            continue;
        }

        const float* gpu = reinterpret_cast<const float*>(resultBytes.Data());
        const float* coverage = reinterpret_cast<const float*>(coverageBytes.Data());
        bool covered = true;
        for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
            const float* cell = coverage + pixel * WarpPreviewComponents;
            const float owner = static_cast<float>(OwnerOf(pixel % WarpSide, pixel / WarpSide));
            covered = covered && cell[0] == 1.0f && cell[1] == static_cast<float>(pixel) &&
                      cell[2] == owner;
        }

        if (!covered) {
            fail("coverage differs (a pixel was not drawn or another triangle drew it)");
            continue;
        }

        // 대조다.
        uint32 mismatches = 0;
        for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
            for (uint32 component = 0; component < WarpPreviewComponents; ++component) {
                const float cpu = entry.cpu[draw.mode][pixel][component];
                const float value = gpu[pixel * WarpPreviewComponents + component];
                if (Matches(cpu, value, item.tolerance)) {
                    continue;
                }

                if (IsRecordedClassDifference(name, pixel, cpu, value)) {
                    printf("    %.*s %s: recorded class difference at pixel %u component %u\n",
                           static_cast<int>(name.ByteCount()), name.Data(), ModeName(draw.mode),
                           pixel, component);
                    continue;
                }

                if (mismatches++ < MismatchReportLimit) {
                    const float* in = entry.inputs.pixels[pixel];
                    fprintf(
                        stderr,
                        "%.*s %s: pixel %u component %u CPU %.9g (0x%08x) GPU %.9g (0x%08x) "
                        "inputs %.9g %.9g %.9g %.9g\n",
                        static_cast<int>(name.ByteCount()), name.Data(), ModeName(draw.mode), pixel,
                        component, static_cast<double>(cpu), bake_material_test::Bits(cpu),
                        static_cast<double>(value), bake_material_test::Bits(value),
                        static_cast<double>(in[0]), static_cast<double>(in[WarpOperandFloats]),
                        static_cast<double>(in[WarpOperandFloats * 2]), static_cast<double>(in[1]));
                }
            }
        }

        if (mismatches != 0) {
            fprintf(stderr, "%.*s %s: %u mismatching components\n",
                    static_cast<int>(name.ByteCount()), name.Data(), ModeName(draw.mode),
                    mismatches);
            ++failures;
        }
    }

    for (const graphics::TextureHandle target : targets) {
        device.Retire(target);
    }

    device.Retire(noiseGradient.Value());
    device.Retire(noise3D.Value());
    (void)device.WaitIdle();
    const uint64 finished = platform::MonotonicNanoseconds();
    constexpr double NanosecondsPerMillisecond = 1.0e6;
    printf("    WARP comparison: compile %.0f ms, draw and compare %.0f ms\n",
           static_cast<double>(compiled - started) / NanosecondsPerMillisecond,
           static_cast<double>(finished - compiled) / NanosecondsPerMillisecond);
    return failures;
}

} // namespace rocks::bake_material_warp
