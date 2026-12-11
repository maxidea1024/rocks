// 텍스처 보정 golden probe다(Docs/Design/AssetSystem 12.18 TP-D4).
//
// make_golden.py가 UE 5.8 클론의 TextureCompressorModule.cpp에서 함수 구간을 잘라 TcmExtract.inc로
// 묶고, ProbeShim.h와 함께 이 파일을 컴파일한다. UE 코드는 저장소에 복사하지 않는다.
//
// 출력(little endian):
//   KernelGolden.bin — "RTPK", 판 1, 항목 수, 항목마다 { 크기 u32, sharpen f32, 1D 가중치 f32 ×
//   크기, 2D 가중치 f32 × 크기² } (UE FImageKernel2D::BuildSeparatableGaussWithSharpen 결과).
//   MipChainGolden.bin — "RTPM", 판 1, 경우 수, 경우마다(ProcessingGoldenImages.h MipCases 순서)
//   { 이름 길이 u32·이름, mip 수 u32, mip마다 { X·Y·slice 수 u32, FNV-1a 64 u64 }, 전체 float 수가
//   FullDataFloats 이하면 mip마다 float 전부 }.
//   DecodeGolden.bin — "RTPD", 판 1, UE sRGBToLinearTable·Pow22OneOver255Table·v × (1/255) 각 256
//   f32.
//   AdjustGolden.bin — "RTPA", 판 1, 그 뒤 네 묶음(AdjustGoldenImages.h 순서):
//   보정 경우 수, 경우마다 { NeedAdjustImageColors u32, texel 수 u32, 보정한 RGBA f32 전부 }
//   (AdjustColorsNew·Old), Bokeh 경우 수, 경우마다 { texel 수 u32, RGBA f32 전부 }
//   (ComputeBokehAlpha), 알파 min·max 경우 수, 경우마다 { min.A f32, max.A f32 }
//   (ComputeChannelLinearMinMax_Generic + 층 접기), 알파 판정 경우 수, 경우마다 { 판정 가능 u32,
//   투명 u32 }(DetermineAlphaChannelTransparency).
//   DownscaleGolden.bin — "RTPS", 판 1, 크기 경우 수, 경우마다 { X u32, Y u32 }
//   (GetDownscaleFinalSizeAndClampedDownscale), 그림 경우 수, 경우마다 { X u32, Y u32, RGBA f32
//   전부 } (DownscaleImage — 새 경로는 stb_image_resize2, 옛 경로는 TCM 원본). CompositeGolden.bin
//   — "RTPC", 판 1, 경우 수, 경우마다 { 성공 u32, 법선 mip 수 u32, 법선 mip마다 FNV-1a 64 u64, 대상
//   mip 수 u32, 대상 mip마다 RGBA f32 전부(성공일 때) }. AngularGolden.bin — "RTPG", 판 1, 경우
//   수, 경우마다(AngularGoldenImages.h 순서) { mip 수 u32, mip마다 { 한 변 u32, FNV-1a 64 u64 },
//   전체 float 수가 FullDataFloats 이하면 mip마다 RGBA f32 전부 } (GenerateAngularFilteredMips).
//   YCoCgGolden.bin — "RTPY", 판 1, 경우 수, 경우마다(YCoCgGoldenImages.h 순서) { mip 수 u32,
//   mip마다 RGBA f32 전부 } (ApplyYCoCgBlockScale). LongLatGolden.bin — "RTPL", 판 1, 경우 수,
//   경우마다(LongLatGoldenImages.h 순서) { 면 한 변 u32, 면 6장 FNV-1a 64 u64, 전체 float 수가
//   FullDataFloats 이하면 RGBA f32 전부 } (GenerateBaseCubeMipFromLongitudeLatitude2D — Renderer
//   28.10절 RS5h1).
//
// 사용: TextureProcessingProbe <출력 디렉터리>

#include "ProbeShim.h"

// UE ImageCore.cpp 1823–1828과 같은 설정으로 UE 클론의 stb_image_resize2를 컴파일한다(저장소에
// 복사하지 않는다 — make_golden.py가 include 경로를 준다).
#define STBIR_ASSERT(x) check(x)
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#define STBIR_DONT_CHANGE_FP_CONTRACT
#include <stb_image_resize2.h>

// 기준 판은 Angular 구간의 C sinf·cosf와 위도·경도 조회의 atan2·acos를 DeterministicMath 판으로
// 바꾼다(12.18 TP6, Renderer 28.10절 RS5h1).
#if !ROCKS_PROBE_UE_LIBM
#define sinf ProbeSinf
#define cosf ProbeCosf
#define atan2 ProbeAtan2
#define acos ProbeAcos
#endif
#include "TcmExtract.inc"
#undef sinf
#undef cosf
#undef atan2
#undef acos

// FTextureCompressorModule 멤버(ApplyCompositeTextureToMips)를 감싼다.
struct FTextureCompressorProbe {
#include "TcmClassExtract.inc"
};

#include "../../Engine/Source/Developer/TextureTools/Tests/AdjustGoldenImages.h"
#include "../../Engine/Source/Developer/TextureTools/Tests/DownscaleGoldenImages.h"
#include "../../Engine/Source/Developer/TextureTools/Tests/CompositeGoldenImages.h"
#include "../../Engine/Source/Developer/TextureTools/Tests/AngularGoldenImages.h"
#include "../../Engine/Source/Developer/TextureTools/Tests/YCoCgGoldenImages.h"
#include "../../Engine/Source/Developer/TextureTools/Tests/LongLatGoldenImages.h"

#include <cfloat>
#include <cstring>
#include <string>

namespace {

constexpr uint32 KernelGoldenVersion = 1;

struct KernelCase {
    uint32 size;
    float sharpen;
};

void PutU32(std::vector<uint8>& out, uint32 value) {
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<uint8>(value >> shift));
    }
}

void PutF32(std::vector<uint8>& out, float value) {
    uint32 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    PutU32(out, bits);
}

bool WriteFile(const std::string& path, const std::vector<uint8>& bytes) {
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) {
        return false;
    }

    const bool written = std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
    return std::fclose(file) == 0 && written;
}

// UE가 만드는 커널 전부다: SimpleAverage 2, Blur n(UE GetMipGenSettings — 크기 2 + 2n, sharpen
// −2n), Sharpen n(크기 8, sharpen n × 0.2f — float 곱), 합성 법선 사슬(6·7탭 Gauss −3.5 — TCM
// 3951·1263).
std::vector<KernelCase> KernelCases() {
    std::vector<KernelCase> cases;
    cases.push_back({2, 0.0f});
    for (int32 blur = 1; blur <= 5; ++blur) {
        cases.push_back({static_cast<uint32>(2 + 2 * blur), static_cast<float>(-blur * 2)});
    }

    for (int32 sharpen = 0; sharpen <= 10; ++sharpen) {
        cases.push_back({8, sharpen * 0.2f});
    }

    cases.push_back({6, -3.5f});
    cases.push_back({7, -3.5f});
    return cases;
}

std::vector<uint8> KernelGolden() {
    const std::vector<KernelCase> cases = KernelCases();
    std::vector<uint8> out = {'R', 'T', 'P', 'K'};
    PutU32(out, KernelGoldenVersion);
    PutU32(out, static_cast<uint32>(cases.size()));
    for (const KernelCase& one : cases) {
        FImageKernel2D kernel;
        kernel.BuildSeparatableGaussWithSharpen(one.size, one.sharpen);
        check(kernel.GetFilterTableSize() == one.size);
        PutU32(out, one.size);
        PutF32(out, one.sharpen);
        for (uint32 x = 0; x < one.size; ++x) {
            PutF32(out, kernel.Get1D(x));
        }

        for (uint32 y = 0; y < one.size; ++y) {
            for (uint32 x = 0; x < one.size; ++x) {
                PutF32(out, kernel.GetAt(x, y));
            }
        }
    }

    return out;
}

namespace pg = rocks::test::processing_golden;

constexpr uint32 DecodeGoldenVersion = 1;

// UE 8비트 디코딩 표다(12.18 TP2a): sRGB 표, Pow22 표, FColor::DequantizeUNorm8ToFloat 식(Color.h
// 675 — v × (1/255)).
std::vector<uint8> DecodeGolden() {
    std::vector<uint8> out = {'R', 'T', 'P', 'D'};
    PutU32(out, DecodeGoldenVersion);
    for (uint32 value = 0; value < 256; ++value) {
        PutF32(out, FLinearColor::sRGBToLinearTable[value]);
    }

    for (uint32 value = 0; value < 256; ++value) {
        PutF32(out, FLinearColor::Pow22OneOver255Table[value]);
    }

    for (uint32 value = 0; value < 256; ++value) {
        PutF32(out, (float)value * (1.f / 255.f));
    }

    return out;
}

constexpr uint32 MipChainGoldenVersion = 1;

void PutU64(std::vector<uint8>& out, uint64 value) {
    PutU32(out, static_cast<uint32>(value));
    PutU32(out, static_cast<uint32>(value >> 32));
}

ETextureClass ClassOf(pg::Dimension dimension) {
    switch (dimension) {
    case pg::Volume:
        return ETextureClass::Volume;
    case pg::Cube:
        return ETextureClass::Cube;
    case pg::CubeArray:
        return ETextureClass::CubeArray;
    case pg::Array:
        return ETextureClass::Array;
    default:
        return ETextureClass::TwoD;
    }
}

// UE GetTextureBuildSettings(TDD 1140–1340)의 mip 관련 칸이다. GetMipGenSettings는 잘라 온
// 원본이고, alpha coverage 조건(TDD 1159–1170)만 손으로 옮긴다.
FTextureBuildSettings SettingsFor(const pg::MipCase& one) {
    UTexture texture;
    texture.MipGenSettings = static_cast<TextureMipGenSettings>(one.mipGen);
    texture.CompressionSettings = static_cast<TextureCompressionSettings>(one.compression);
    texture.Class = ClassOf(one.dimension);
    UTextureLODSettings lod;
    FTextureBuildSettings settings;
    TextureMipGenSettings mipGen = TMGS_SimpleAverage;
    lod.GetMipGenSettings(texture, mipGen, settings.MipSharpening, settings.SharpenMipKernelSize,
                          settings.bDownsampleWithAverage, settings.bSharpenWithoutColorShift,
                          settings.bBorderColorBlack);
    settings.MipGenSettings = static_cast<uint8>(mipGen);
    settings.bPreserveBorder = one.preserveBorder;
    settings.bCubemap = one.dimension == pg::Cube || one.dimension == pg::CubeArray;
    settings.bVolume = one.dimension == pg::Volume;
    settings.bTextureArray = one.dimension == pg::Array || one.dimension == pg::CubeArray;
    settings.bUseNewMipFilter = one.useNewMipFilter;
    settings.TextureAddressModeX = static_cast<int32>(one.addressX);
    settings.TextureAddressModeY = static_cast<int32>(one.addressY);
    // UE 텍스처 값은 double(FVector4)이고 빌드 설정은 FVector4f다.
    const double thresholds[4] = {one.thresholdMilli[0] / 1000.0, one.thresholdMilli[1] / 1000.0,
                                  one.thresholdMilli[2] / 1000.0, one.thresholdMilli[3] / 1000.0};
    if (thresholds[0] != 0.0 || thresholds[1] != 0.0 || thresholds[2] != 0.0 ||
        thresholds[3] != 0.0) {
        settings.bDoScaleMipsForAlphaCoverage = true;
        settings.AlphaCoverageThresholds =
            FVector4f(static_cast<float>(thresholds[0]), static_cast<float>(thresholds[1]),
                      static_cast<float>(thresholds[2]), static_cast<float>(thresholds[3]));
    }

    return settings;
}

uint32 MipCount(const FImage& top, bool volume) {
    int64 longest = top.SizeX > top.SizeY ? top.SizeX : top.SizeY;
    if (volume && top.NumSlices > longest) {
        longest = top.NumSlices;
    }

    uint32 count = 1;
    while (longest > 1) {
        longest >>= 1;
        ++count;
    }

    return count;
}

// UE BuildTextureMips(TCM 4126–4722)의 mip 부분이다(손으로 옮긴 driver): 최대 크기 단계 경로(4330–
// 4433 — GenerateMipChain(…, 1) 반복), mip 0 복사, 나머지 사슬(4642).
std::vector<FImage> BuildChain(const pg::MipCase& one, const FTextureBuildSettings& settings) {
    FImage base(one.sizeX, one.sizeY, one.slices, ERawImageFormat::RGBA32F);
    pg::Generate(one, &base.AsRGBA32F()->R);
    FImage top = base;
    if (one.maxSize != 0) {
        TArray<FImage> steps;
        steps.Empty(20);
        ITextureCompressorModule::GenerateMipChain(settings, base, steps, 1);
        while (steps.Last().SizeX > one.maxSize || steps.Last().SizeY > one.maxSize) {
            FImage& last = steps.Last();
            ITextureCompressorModule::GenerateMipChain(settings, last, steps, 1);
        }

        top = steps.Last();
    }

    const uint32 count = one.mipGen == pg::NoMipmaps ? 1 : MipCount(top, settings.bVolume);
    TArray<FImage> chain;
    chain.Empty(count);
    chain.Emplace_GetRef(top);
    if (count > 1) {
        ITextureCompressorModule::GenerateMipChain(settings, chain[0], chain, MAX_uint32);
    }

    check(chain.Num() == count);
    return chain.Items;
}

std::vector<uint8> MipChainGolden() {
    std::vector<uint8> out = {'R', 'T', 'P', 'M'};
    PutU32(out, MipChainGoldenVersion);
    PutU32(out, pg::MipCaseCount);
    for (const pg::MipCase& one : pg::MipCases) {
        const std::vector<FImage> chain = BuildChain(one, SettingsFor(one));
        const uint32 nameBytes = static_cast<uint32>(std::strlen(one.name));
        PutU32(out, nameBytes);
        out.insert(out.end(), one.name, one.name + nameBytes);
        PutU32(out, static_cast<uint32>(chain.size()));
        uint64 floats = 0;
        for (const FImage& mip : chain) {
            PutU32(out, static_cast<uint32>(mip.SizeX));
            PutU32(out, static_cast<uint32>(mip.SizeY));
            PutU32(out, static_cast<uint32>(mip.NumSlices));
            const uint64 bytes = static_cast<uint64>(mip.GetNumPixels()) * sizeof(FLinearColor);
            PutU64(out, pg::Fnv1a64(mip.RawData.Items.data(), bytes));
            floats += static_cast<uint64>(mip.GetNumPixels()) * 4;
        }

        if (floats <= pg::FullDataFloats) {
            for (const FImage& mip : chain) {
                const uint64 bytes = static_cast<uint64>(mip.GetNumPixels()) * sizeof(FLinearColor);
                out.insert(out.end(), mip.RawData.Items.data(), mip.RawData.Items.data() + bytes);
            }
        }
    }

    return out;
}

constexpr uint32 AdjustGoldenVersion = 1;
constexpr uint32 DownscaleGoldenVersion = 1;

} // namespace

// UE ResizeImage(ImageCore.cpp 2106–2273)의 RGBA32F 갈래다: 평면마다, 같은 크기·복사 필터면 복사,
// 아니면 STBIR_RGBA_PM float(알파 가중 없음)·MapFilterToStb의 필터·가장자리·사용자 커널로 한 번에
// 재표본한다(UE의 출력 행 분할은 결과를 바꾸지 않는다).
void FImageCore::ResizeImageAllocDest(const FImageView& source, FImage& dest, int32 sizeX,
                                      int32 sizeY, EResizeImageFilter filter) {
    dest.Init(sizeX, sizeY, source.NumSlices, ERawImageFormat::RGBA32F);
    for (int64 slice = 0; slice < source.NumSlices; ++slice) {
        FLinearColor* from =
            static_cast<FLinearColor*>(source.RawData) + slice * source.SizeX * source.SizeY;
        FLinearColor* to = dest.AsRGBA32F() + slice * dest.SizeX * dest.SizeY;
        if (source.SizeX == sizeX && source.SizeY == sizeY && FilterIsNopWhenSameSize(filter)) {
            std::memcpy(to, from, static_cast<size_t>(sizeX * sizeY) * sizeof(FLinearColor));
            continue;
        }

        STBIR_RESIZE resize;
        stbir_resize_init(
            &resize, from, static_cast<int>(source.SizeX), static_cast<int>(source.SizeY),
            static_cast<int>(source.SizeX * sizeof(FLinearColor)), to, sizeX, sizeY,
            static_cast<int>(sizeX * sizeof(FLinearColor)), STBIR_RGBA_PM, STBIR_TYPE_FLOAT);
        stbir_set_pixel_layouts(&resize, STBIR_RGBA_PM, STBIR_RGBA_PM);
        stbir_set_datatypes(&resize, STBIR_TYPE_FLOAT, STBIR_TYPE_FLOAT);
        stbir_edge edgeX;
        stbir_edge edgeY;
        stbir_kernel_and_support kernelX;
        stbir_kernel_and_support kernelY;
        const stbir_filter filterX = MapFilterToStb(filter, source.SizeX, sizeX, 0, edgeX, kernelX);
        const stbir_filter filterY = MapFilterToStb(filter, source.SizeY, sizeY, 0, edgeY, kernelY);
        stbir_set_edgemodes(&resize, edgeX, edgeY);
        stbir_set_filters(&resize, filterX, filterY);
        stbir_set_filter_callbacks(&resize, kernelX.kernel, kernelX.support, kernelY.kernel,
                                   kernelY.support);
        check(stbir_resize_extended(&resize) != 0);
    }
}

namespace {

constexpr uint32 CompositeGoldenVersion = 1;

// UE BuildTexture 3940–3962의 법선 사슬(BuildTextureMips DefaultSettings — NormalizeMip →
// GenerateTopMip → GenerateMipChain)과 ApplyCompositeTextureToMips다. 선형 입력이라 선형화는 없다.
std::vector<uint8> CompositeGolden() {
    std::vector<uint8> out = {'R', 'T', 'P', 'C'};
    PutU32(out, CompositeGoldenVersion);
    PutU32(out, pg::CompositeCaseCount);
    for (const pg::CompositeCase& one : pg::CompositeCases) {
        FTextureBuildSettings settings;
        settings.MipSharpening = -3.5f;
        settings.SharpenMipKernelSize = 6;
        settings.bDownsampleWithAverage = false;
        settings.bSharpenWithoutColorShift = false;
        settings.bBorderColorBlack = false;
        settings.bUseNewMipFilter = one.useNewMipFilter;
        FImage normal(one.normalX, one.normalY, one.normalSlices, ERawImageFormat::RGBA32F);
        pg::GenerateCompositeNormal(one, &normal.AsRGBA32F()->R);
        NormalizeMip(normal);
        FImage top;
        GenerateTopMip(normal, top, settings);
        uint32 count = 1;
        for (int64 longest = top.SizeX > top.SizeY ? top.SizeX : top.SizeY; longest > 1;
             longest >>= 1) {
            ++count;
        }

        TArray<FImage> normals;
        normals.Empty(count);
        normals.Emplace_GetRef(top);
        if (count > 1) {
            ITextureCompressorModule::GenerateMipChain(settings, normals[0], normals, MAX_uint32);
        }

        const uint32 levels = pg::CompositeDestLevels(one);
        TArray<FImage> dest;
        dest.Empty(levels);
        for (uint32 level = 0; level < levels; ++level) {
            FImage& mip = dest.Emplace_GetRef(pg::CompositeDestSize(one.destX, level),
                                              pg::CompositeDestSize(one.destY, level),
                                              one.destSlices, ERawImageFormat::RGBA32F);
            pg::GenerateCompositeDest(one, level, &mip.AsRGBA32F()->R);
        }

        FTextureCompressorProbe module;
        const bool ok = module.ApplyCompositeTextureToMips(
            dest, normals, static_cast<uint8>(one.mode), one.power, 0);
        PutU32(out, ok ? 1u : 0u);
        PutU32(out, static_cast<uint32>(normals.Num()));
        for (const FImage& mip : normals.Items) {
            PutU64(out,
                   pg::Fnv1a64(mip.RawData.Items.data(),
                               static_cast<uint64>(mip.GetNumPixels()) * sizeof(FLinearColor)));
        }

        PutU32(out, levels);
        if (ok) {
            for (const FImage& mip : dest.Items) {
                const FLinearColor* colors = mip.AsRGBA32F();
                for (int64 texel = 0; texel < mip.GetNumPixels(); ++texel) {
                    PutF32(out, colors[texel].R);
                    PutF32(out, colors[texel].G);
                    PutF32(out, colors[texel].B);
                    PutF32(out, colors[texel].A);
                }
            }
        }
    }

    return out;
}

constexpr uint32 AngularGoldenVersion = 1;

// UE GenerateAngularFilteredMips(복사한 원본 mip 하나 → 사슬 전체, 분모 GDiffuseConvolveMipLevel
// 4)다. 원본 사슬 배열은 UE처럼 출력 mip 수만큼 자리를 잡는다(평균 mip을 그 안에 더한다).
std::vector<uint8> AngularGolden() {
    std::vector<uint8> out = {'R', 'T', 'P', 'G'};
    PutU32(out, AngularGoldenVersion);
    PutU32(out, pg::AngularCaseCount);
    for (const pg::AngularCase& one : pg::AngularCases) {
        const uint32 numMips = pg::AngularMipCount(one.extent);
        TArray<FImage> chain;
        chain.Empty(numMips);
        FImage& top = chain.Emplace_GetRef(one.extent, one.extent, 6, ERawImageFormat::RGBA32F);
        pg::GenerateAngularFaces(one, &top.AsRGBA32F()->R);
        ITextureCompressorModule::GenerateAngularFilteredMips(chain, static_cast<int32>(numMips),
                                                              pg::AngularDiffuseConvolveMipLevel);
        check(chain.Num() == numMips);
        PutU32(out, numMips);
        uint64 floats = 0;
        for (const FImage& mip : chain.Items) {
            PutU32(out, static_cast<uint32>(mip.SizeX));
            PutU64(out,
                   pg::Fnv1a64(mip.RawData.Items.data(),
                               static_cast<uint64>(mip.GetNumPixels()) * sizeof(FLinearColor)));
            floats += static_cast<uint64>(mip.GetNumPixels()) * 4;
        }

        if (floats <= pg::FullDataFloats) {
            for (const FImage& mip : chain.Items) {
                const FLinearColor* colors = mip.AsRGBA32F();
                for (int64 texel = 0; texel < mip.GetNumPixels(); ++texel) {
                    PutF32(out, colors[texel].R);
                    PutF32(out, colors[texel].G);
                    PutF32(out, colors[texel].B);
                    PutF32(out, colors[texel].A);
                }
            }
        }
    }

    return out;
}

constexpr uint32 LongLatGoldenVersion = 1;

// UE GenerateBaseCubeMipFromLongitudeLatitude2D(위도·경도 RGBA32F 선형 한 장 → 면 6장)다.
std::vector<uint8> LongLatGolden() {
    std::vector<uint8> out = {'R', 'T', 'P', 'L'};
    PutU32(out, LongLatGoldenVersion);
    PutU32(out, pg::LongLatCaseCount);
    for (const pg::LongLatCase& one : pg::LongLatCases) {
        FImage source(one.width, one.height, 1, ERawImageFormat::RGBA32F);
        pg::GenerateLongLatSource(one, &source.AsRGBA32F()->R);
        FTextureBuildSettings settings;
        settings.MaxTextureResolution = one.maxResolution;
        FImage cube;
        ITextureCompressorModule::GenerateBaseCubeMipFromLongitudeLatitude2D(&cube, source,
                                                                             settings);
        check(cube.SizeX == cube.SizeY && cube.NumSlices == 6);
        PutU32(out, static_cast<uint32>(cube.SizeX));
        PutU64(out, pg::Fnv1a64(cube.RawData.Items.data(),
                                static_cast<uint64>(cube.GetNumPixels()) * sizeof(FLinearColor)));
        if (static_cast<uint64>(cube.GetNumPixels()) * 4 <= pg::FullDataFloats) {
            const FLinearColor* colors = cube.AsRGBA32F();
            for (int64 texel = 0; texel < cube.GetNumPixels(); ++texel) {
                PutF32(out, colors[texel].R);
                PutF32(out, colors[texel].G);
                PutF32(out, colors[texel].B);
                PutF32(out, colors[texel].A);
            }
        }
    }

    return out;
}

constexpr uint32 YCoCgGoldenVersion = 1;

// UE ApplyYCoCgBlockScale(사슬 전체)다.
std::vector<uint8> YCoCgGolden() {
    std::vector<uint8> out = {'R', 'T', 'P', 'Y'};
    PutU32(out, YCoCgGoldenVersion);
    PutU32(out, pg::YCoCgCaseCount);
    for (const pg::YCoCgCase& one : pg::YCoCgCases) {
        TArray<FImage> chain;
        chain.Empty(one.levels);
        for (uint32 level = 0; level < one.levels; ++level) {
            FImage& mip =
                chain.Emplace_GetRef(pg::YCoCgSize(one.x, level), pg::YCoCgSize(one.y, level),
                                     one.slices, ERawImageFormat::RGBA32F);
            pg::GenerateYCoCgLevel(one, level, &mip.AsRGBA32F()->R);
        }

        ApplyYCoCgBlockScale(chain);
        PutU32(out, one.levels);
        for (const FImage& mip : chain.Items) {
            const FLinearColor* colors = mip.AsRGBA32F();
            for (int64 texel = 0; texel < mip.GetNumPixels(); ++texel) {
                PutF32(out, colors[texel].R);
                PutF32(out, colors[texel].G);
                PutF32(out, colors[texel].B);
                PutF32(out, colors[texel].A);
            }
        }
    }

    return out;
}

std::vector<uint8> DownscaleGolden() {
    std::vector<uint8> out = {'R', 'T', 'P', 'S'};
    PutU32(out, DownscaleGoldenVersion);
    PutU32(out, pg::DownscaleSizeCaseCount);
    for (const pg::DownscaleSizeCase& one : pg::DownscaleSizeCases) {
        FTextureBuildSettings settings;
        settings.Downscale = one.downscale;
        settings.bUseNewMipFilter = one.useNewMipFilter;
        int32 sizeX = 0;
        int32 sizeY = 0;
        (void)GetDownscaleFinalSizeAndClampedDownscale(
            static_cast<int32>(one.sizeX), static_cast<int32>(one.sizeY),
            FTextureDownscaleSettings(settings), sizeX, sizeY);
        PutU32(out, static_cast<uint32>(sizeX));
        PutU32(out, static_cast<uint32>(sizeY));
    }

    PutU32(out, pg::DownscaleImageCaseCount);
    for (uint32 index = 0; index < pg::DownscaleImageCaseCount; ++index) {
        const pg::DownscaleImageCase one = pg::DownscaleImageCaseAt(index);
        FImage source(one.sizeX, one.sizeY, 1, ERawImageFormat::RGBA32F);
        pg::GenerateDownscale(one, &source.AsRGBA32F()->R);
        FTextureBuildSettings settings;
        settings.Downscale = one.downscale;
        settings.DownscaleOptions = static_cast<uint8>(one.options);
        settings.bUseNewMipFilter = one.useNewMipFilter;
        FImage dest;
        DownscaleImage(source, dest, FTextureDownscaleSettings(settings));
        PutU32(out, static_cast<uint32>(dest.SizeX));
        PutU32(out, static_cast<uint32>(dest.SizeY));
        const FLinearColor* colors = dest.AsRGBA32F();
        for (int64 texel = 0; texel < dest.GetNumPixels(); ++texel) {
            PutF32(out, colors[texel].R);
            PutF32(out, colors[texel].G);
            PutF32(out, colors[texel].B);
            PutF32(out, colors[texel].A);
        }
    }

    return out;
}

// 경우의 설정을 UE 빌드 설정으로 옮긴다(TDD 1148–1155·1349–1351 — 그대로).
FTextureBuildSettings AdjustSettings(const pg::AdjustCase& one) {
    FTextureBuildSettings settings;
    settings.ColorAdjustment.AdjustBrightness = one.brightness;
    settings.ColorAdjustment.AdjustBrightnessCurve = one.brightnessCurve;
    settings.ColorAdjustment.AdjustVibrance = one.vibrance;
    settings.ColorAdjustment.AdjustSaturation = one.saturation;
    settings.ColorAdjustment.AdjustRGBCurve = one.rgbCurve;
    settings.ColorAdjustment.AdjustHue = one.hue;
    settings.ColorAdjustment.AdjustMinAlpha = one.minAlpha;
    settings.ColorAdjustment.AdjustMaxAlpha = one.maxAlpha;
    settings.bChromaKeyTexture = one.chromaKey;
    settings.ChromaKeyThreshold = one.chromaKeyThreshold;
    settings.ChromaKeyColor = FColor{one.key[0], one.key[1], one.key[2], one.key[3]};
    settings.bHDRSource = one.hdrSource;
    settings.bUseNewMipFilter = one.useNewMipFilter;
    return settings;
}

std::vector<uint8> AdjustGolden() {
    std::vector<uint8> out = {'R', 'T', 'P', 'A'};
    PutU32(out, AdjustGoldenVersion);
    PutU32(out, pg::AdjustCaseCount);
    for (uint32 index = 0; index < pg::AdjustCaseCount; ++index) {
        const pg::AdjustCase one = pg::AdjustCaseAt(index);
        const FTextureBuildSettings settings = AdjustSettings(one);
        const FLinearColor key(settings.ChromaKeyColor);
        const float keyFloats[4] = {key.R, key.G, key.B, key.A};
        const uint32 count = one.sizeX * one.sizeY;
        std::vector<FLinearColor> colors(count);
        pg::GenerateAdjust(one, keyFloats, &colors[0].R);
        if (one.useNewMipFilter) {
            AdjustColorsNew(colors.data(), count, settings);
        } else {
            AdjustColorsOld(colors.data(), count, settings);
        }

        PutU32(out, NeedAdjustImageColors(settings) ? 1u : 0u);
        PutU32(out, count);
        for (const FLinearColor& color : colors) {
            PutF32(out, color.R);
            PutF32(out, color.G);
            PutF32(out, color.B);
            PutF32(out, color.A);
        }
    }

    PutU32(out, pg::BokehCaseCount);
    for (const pg::BokehCase& one : pg::BokehCases) {
        FImage image(one.sizeX, one.sizeY, one.slices, ERawImageFormat::RGBA32F);
        pg::GenerateBokeh(one, &image.AsRGBA32F()->R);
        ComputeBokehAlpha(image);
        const uint32 count = static_cast<uint32>(image.GetNumPixels());
        PutU32(out, count);
        for (uint32 texel = 0; texel < count; ++texel) {
            const FLinearColor& color = image.AsRGBA32F()[texel];
            PutF32(out, color.R);
            PutF32(out, color.G);
            PutF32(out, color.B);
            PutF32(out, color.A);
        }
    }

    // 원본 층 min·max(Texture.cpp 4915–4950 — 블록 하나의 층 접기를 손으로 옮김).
    PutU32(out, pg::AlphaRangeCaseCount);
    for (const pg::AlphaRangeCase& one : pg::AlphaRangeCases) {
        FImage image(one.sizeX, one.sizeY, one.slices, ERawImageFormat::RGBA32F);
        pg::GenerateAlphaRange(one, ProbeFloat(0x7FC00000u), ProbeFloat(0x7F800000u),
                               &image.AsRGBA32F()->R);
        FLinearColor minColor;
        FLinearColor maxColor;
        ComputeChannelLinearMinMax_Generic(image, minColor, maxColor);
        FLinearColor totalMin(FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX);
        FLinearColor totalMax(-FLT_MAX, -FLT_MAX, -FLT_MAX, -FLT_MAX);
        totalMin.A = FMath::Min(minColor.A, totalMin.A);
        totalMax.A = FMath::Max(maxColor.A, totalMax.A);
        PutF32(out, totalMin.A);
        PutF32(out, totalMax.A);
    }

    PutU32(out, pg::AlphaJudgeCaseCount);
    for (const pg::AlphaJudgeCase& one : pg::AlphaJudgeCases) {
        pg::AdjustCase adjust =
            pg::MakeSetCase(pg::AdjustSets[one.adjustSet], one.useNewMipFilter, one.hdrSource);
        adjust.chromaKey = one.chromaKey;
        FTextureBuildSettings settings = AdjustSettings(adjust);
        settings.bComputeBokehAlpha = one.bokeh;
        // RGB는 결과 알파에 영향이 없다 — 임의 값.
        const FLinearColor minimum(0.25f, 0.5f, 0.75f, one.minimum);
        const FLinearColor maximum(0.75f, 0.5f, 0.25f, one.maximum);
        bool transparent = false;
        const bool known = ITextureCompressorModule::DetermineAlphaChannelTransparency(
            settings, minimum, maximum, transparent);
        PutU32(out, known ? 1u : 0u);
        PutU32(out, transparent ? 1u : 0u);
    }

    return out;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: TextureProcessingProbe <output directory>\n");
        return 2;
    }

    const std::string directory = argv[1];
    if (!WriteFile(directory + "/KernelGolden.bin", KernelGolden()) ||
        !WriteFile(directory + "/MipChainGolden.bin", MipChainGolden()) ||
        !WriteFile(directory + "/DecodeGolden.bin", DecodeGolden()) ||
        !WriteFile(directory + "/AdjustGolden.bin", AdjustGolden()) ||
        !WriteFile(directory + "/DownscaleGolden.bin", DownscaleGolden()) ||
        !WriteFile(directory + "/CompositeGolden.bin", CompositeGolden()) ||
        !WriteFile(directory + "/AngularGolden.bin", AngularGolden()) ||
        !WriteFile(directory + "/YCoCgGolden.bin", YCoCgGolden()) ||
        !WriteFile(directory + "/LongLatGolden.bin", LongLatGolden())) {
        std::fprintf(stderr, "cannot write golden files under %s\n", directory.c_str());
        return 1;
    }

    return 0;
}
