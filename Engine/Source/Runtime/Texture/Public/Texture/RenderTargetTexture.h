#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Meta/Annotations.h>
#include <Texture/Texture.h>
#include <Texture/TextureEnums.h>

// GPU가 그린 결과를 담고 머티리얼과 도구가 보통 텍스처처럼 읽는 에셋이다
// (Docs/Design/RenderTargetTexture 4장, UE 5.8 UTextureRenderTarget과 파생 넷). 원본도 쿠킹
// mip도 없다. 필드가 GPU 텍스처의 모양을 정하고, 텍스처 렌더 캐시가 그 모양으로 만들어 clearColor로
// 지운다. 쿠킹은 대상 프로필로 푼 샘플러만 platformData.sampler에 채운다.
namespace rocks {

// render target의 픽셀 형식이다(저장 형식이라 값을 바꾸지 않는다). 0–10은 UE
// ETextureRenderTargetFormat과 같은 값이고, 정수 둘은 UE가 OverrideFormat으로만 주는 형식이다.
ROCKS_ENUM(ScriptType)
enum class RenderTargetTextureFormat : uint8 {
    R8 = 0,
    RG8 = 1,
    RGBA8 = 2,
    RGBA8Srgb ROCKS_ENUMERATOR(DisplayName = "RGBA8 sRGB") = 3,
    R16Float = 4,
    RG16Float = 5,
    RGBA16Float = 6,
    R32Float = 7,
    RG32Float = 8,
    RGBA32Float = 9,
    RGB10A2 = 10,
    // 머티리얼이 샘플링하지 못한다(compute가 읽고 쓴다 — 원자 연산을 할 수 있다).
    R32Sint = 11,
    R32Uint = 12,
};

// 한 변과 층의 상한이다(UE 편집기의 범위 — volume은 세 변 모두 2048).
inline constexpr uint32 RenderTargetTextureMaxSize = 16384;
inline constexpr uint32 RenderTargetTextureMaxVolumeSize = 2048;
inline constexpr uint32 RenderTargetTextureMaxSlices = 2048;

// format의 GPU 픽셀 형식이다. 목록에 없는 값이면 Unknown이다.
ROCKS_TEXTURE_API graphics::PixelFormat
RenderTargetPixelFormat(RenderTargetTextureFormat format) noexcept;

// format이 정수 형식인지다(필터·블렌드·mip 만들기를 할 수 없다).
constexpr bool IsIntegerRenderTargetFormat(RenderTargetTextureFormat format) noexcept {
    return format == RenderTargetTextureFormat::R32Sint ||
           format == RenderTargetTextureFormat::R32Uint;
}

// render target의 공통 설정이다(UE UTextureRenderTarget — 추상). 기반 Texture의 설정 가운데
// 샘플링에 쓰는 filter와 lodGroup만 뜻이 있다. srgb는 고르지 않는다 — targetFormat에서 정하고
// 편집·쿠킹이 맞춘다(NormalizeRenderTargetSettings).
ROCKS_CLASS(Abstract, HideCategories = "Compression;Adjustments;Compositing",
            HideFields =
                "doScaleMipsForAlphaCoverage;alphaCoverageThresholds;useNewMipFilter;"
                "preserveBorder;flipGreenChannel;powerOfTwoMode;paddingColor;padWithBorderColor;"
                "resizeDuringBuildX;resizeDuringBuildY;mipGenSettings;normalizeNormals;"
                "useLegacyGamma;sourceColorSettings;mipLoadOptions;virtualTextureStreamingPriority;"
                "virtualTexturePrefetchMips;availability;srgb;virtualTextureStreaming")
class ROCKS_TEXTURE_API RenderTargetTexture : public Texture {
    ROCKS_GENERATED_BODY()

public:
    explicit RenderTargetTexture(Allocator& allocator) noexcept : Texture(allocator) {
        // UE UTextureRenderTarget 생성자다(TextureRenderTarget.cpp 25–38). srgb는 기본 형식
        // RGBA16Float에 맞춘 값이다(UE는 참으로 두고 IsSRGB로 따로 묻는다).
        lodGroup = TextureGroup::RenderTarget;
        neverStream = 1;
        srgb = 0;
    }

    ROCKS_PROPERTY(Edit, Category = "Render Target", DisplayName = "Render Target Format")
    RenderTargetTextureFormat targetFormat = RenderTargetTextureFormat::RGBA16Float;
    // 만들 때와 모양을 바꾼 뒤에 칠하는 색이다(선형 — sRGB 형식이면 장치가 인코딩한다).
    ROCKS_PROPERTY(Edit, Category = "Render Target")
    LinearColor clearColor = LinearColor(0.0f, 0.0f, 0.0f, 1.0f);
    // compute 셰이더가 쓸 수 있게 만든다(UE bSupportsUAV). 꺼진 대상에 쓰려고 하면 Unsupported다.
    ROCKS_PROPERTY(Edit, Category = "Render Target", Advanced) bool supportsStorage = false;
    // 쓰기가 끝날 때마다 mip을 다시 만든다(UE bAutoGenerateMips).
    ROCKS_PROPERTY(Edit, Category = "Render Target") bool autoGenerateMips = false;
    // mip을 만드는 필터다. Nearest만 다르고 나머지는 면적 평균이다(5.4절).
    ROCKS_PROPERTY(Edit, Category = "Render Target", Advanced, EnableIf = "autoGenerateMips")
    TextureFilter mipsFilter = TextureFilter::Default;
};

// 2D render target이다(UE UTextureRenderTarget2D).
ROCKS_CLASS()
class ROCKS_TEXTURE_API RenderTargetTexture2D final : public RenderTargetTexture {
    ROCKS_GENERATED_BODY()

public:
    using RenderTargetTexture::RenderTargetTexture;

    ROCKS_PROPERTY(Edit, Category = "Render Target", Min = 1, Max = 16384) uint32 sizeX = 1;
    ROCKS_PROPERTY(Edit, Category = "Render Target", Min = 1, Max = 16384) uint32 sizeY = 1;
    ROCKS_PROPERTY(Edit, Category = "Render Target", DisplayName = "X-axis Tiling Method")
    TextureAddress addressX = TextureAddress::Wrap;
    ROCKS_PROPERTY(Edit, Category = "Render Target", DisplayName = "Y-axis Tiling Method")
    TextureAddress addressY = TextureAddress::Wrap;
};

// 2D 배열 render target이다(UE UTextureRenderTarget2DArray).
ROCKS_CLASS()
class ROCKS_TEXTURE_API RenderTargetTexture2DArray final : public RenderTargetTexture {
    ROCKS_GENERATED_BODY()

public:
    using RenderTargetTexture::RenderTargetTexture;

    ROCKS_PROPERTY(Edit, Category = "Render Target", Min = 1, Max = 16384) uint32 sizeX = 1;
    ROCKS_PROPERTY(Edit, Category = "Render Target", Min = 1, Max = 16384) uint32 sizeY = 1;
    ROCKS_PROPERTY(Edit, Category = "Render Target", Min = 1, Max = 2048) uint32 slices = 1;
    ROCKS_PROPERTY(Edit, Category = "Render Target", DisplayName = "X-axis Tiling Method")
    TextureAddress addressX = TextureAddress::Wrap;
    ROCKS_PROPERTY(Edit, Category = "Render Target", DisplayName = "Y-axis Tiling Method")
    TextureAddress addressY = TextureAddress::Wrap;
};

// cube render target이다(UE UTextureRenderTargetCube — 면은 정사각형, 주소는 Clamp).
ROCKS_CLASS()
class ROCKS_TEXTURE_API RenderTargetTextureCube final : public RenderTargetTexture {
    ROCKS_GENERATED_BODY()

public:
    using RenderTargetTexture::RenderTargetTexture;

    ROCKS_PROPERTY(Edit, Category = "Render Target", Min = 1, Max = 16384) uint32 sizeX = 1;
};

// 볼륨 render target이다(UE UTextureRenderTargetVolume — 주소는 Clamp).
ROCKS_CLASS()
class ROCKS_TEXTURE_API RenderTargetVolumeTexture final : public RenderTargetTexture {
    ROCKS_GENERATED_BODY()

public:
    using RenderTargetTexture::RenderTargetTexture;

    ROCKS_PROPERTY(Edit, Category = "Render Target", Min = 1, Max = 2048) uint32 sizeX = 1;
    ROCKS_PROPERTY(Edit, Category = "Render Target", Min = 1, Max = 2048) uint32 sizeY = 1;
    ROCKS_PROPERTY(Edit, Category = "Render Target", Min = 1, Max = 2048) uint32 sizeZ = 1;
};

// GPU 텍스처를 만드는 데 필요한 값의 사본이다(객체를 빌리지 않는다). 에셋과 실행 중에 만든 render
// target이 함께 쓴다.
struct RenderTargetTextureDesc {
    // TextureCubeArray는 없다(그런 에셋 타입이 없고 mip을 만들 수 없다).
    TextureDimension dimension = TextureDimension::Texture2D;
    uint32 sizeX = 1;
    uint32 sizeY = 1;
    // volume의 깊이다(그 밖은 1).
    uint32 sizeZ = 1;
    // 배열의 층 수다(그 밖은 1 — cube도 1이다).
    uint32 slices = 1;
    RenderTargetTextureFormat format = RenderTargetTextureFormat::RGBA16Float;
    LinearColor clearColor = LinearColor(0.0f, 0.0f, 0.0f, 1.0f);
    bool supportsStorage = false;
    bool autoGenerateMips = false;
    TextureFilter mipsFilter = TextureFilter::Default;
    TextureSamplerSettings sampler;
};

// 실행 중에 바꿀 수 있는 모양이다(5.2절 — 차원과 storage 여부는 바꾸지 못한다). 차원이 쓰지 않는
// 칸은 1이어야 한다(cube는 sizeX와 sizeY가 같다).
struct RenderTargetShape {
    uint32 sizeX = 1;
    uint32 sizeY = 1;
    // volume의 깊이다.
    uint32 sizeZ = 1;
    // 배열의 층 수다.
    uint32 slices = 1;
    RenderTargetTextureFormat format = RenderTargetTextureFormat::RGBA16Float;
    bool autoGenerateMips = false;

    bool operator==(const RenderTargetShape&) const noexcept = default;
};

// desc의 모양을 꺼낸다.
ROCKS_TEXTURE_API RenderTargetShape
RenderTargetShapeOf(const RenderTargetTextureDesc& desc) noexcept;

// desc의 모양을 shape로 바꾼다(차원, storage, clear 색, 필터, 샘플러는 그대로다). 값을 검사하지
// 않는다(CheckRenderTargetDesc).
ROCKS_TEXTURE_API void ApplyRenderTargetShape(const RenderTargetShape& shape,
                                              RenderTargetTextureDesc& desc) noexcept;

// desc가 만들 수 없는 값인 까닭이다.
enum class RenderTargetTextureIssue : uint8 {
    None,
    // 크기나 층이 0이거나 상한을 넘거나, 차원과 맞지 않는다.
    Size,
    // 목록에 없는 형식이나 필터다.
    Value,
    // sRGB 형식은 storage로 쓸 수 없다.
    SrgbStorage,
    // 정수 형식은 mip을 만들 수 없다.
    IntegerMips,
};

// 진단에 쓰는 이름이다("Size" 등).
ROCKS_TEXTURE_API const char* RenderTargetTextureIssueName(RenderTargetTextureIssue issue) noexcept;

// desc로 render target을 만들 수 있는지 본다. 장치의 형식 능력과 크기 한계는 만들 때 장치에 묻는다.
// 까닭이 여럿이면 enum 순서로 첫 번째다.
//
// 사용 예:
//   if (const auto issue = CheckRenderTargetDesc(desc); issue != RenderTargetTextureIssue::None) {
//       return Result<void>::Failure(ErrorCode::InvalidArgument);
//   }
ROCKS_TEXTURE_API RenderTargetTextureIssue
CheckRenderTargetDesc(const RenderTargetTextureDesc& desc) noexcept;

// desc가 만드는 mip 수다: 자동 mip이면 floor(log2(가장 긴 변)) + 1(volume은 깊이도 본다), 아니면
// 1이다(UE CreateResource).
ROCKS_TEXTURE_API uint32 RenderTargetMipCount(const RenderTargetTextureDesc& desc) noexcept;

// 두 desc가 같은 GPU 텍스처로 되는지다(차원·크기·층·형식·mip 수·storage). clear 색, mip 필터,
// 샘플러만 다르면 참이다 — 텍스처와 그 내용을 그대로 둔다.
ROCKS_TEXTURE_API bool SameRenderTargetStorage(const RenderTargetTextureDesc& left,
                                               const RenderTargetTextureDesc& right) noexcept;

// type이 render target 클래스 넷 가운데 하나면 그 차원을 dimension에 쓴다. 아니면 거짓이고
// dimension은 그대로다.
ROCKS_TEXTURE_API bool RenderTargetDimensionOf(const TypeLease& type,
                                               TextureDimension& dimension) noexcept;

// texture의 필드를 desc로 옮긴다. 샘플러는 platformData.sampler다(쿠킹한 에셋 — 에디터 객체는
// 기본값이라 부르는 쪽이 채운다). dimension은 그 객체의 타입에서 얻은 값이어야 한다
// (RenderTargetDimensionOf).
ROCKS_TEXTURE_API RenderTargetTextureDesc ReadRenderTargetDesc(const RenderTargetTexture& texture,
                                                               TextureDimension dimension) noexcept;

// texture의 주소 모드를 sampler의 addressU·V·W에 쓴다(다른 칸은 그대로다). 2D와 배열은 U와 V가
// 에셋의 것이고, 나머지는 Clamp다. 쿠킹하지 않은 에디터 객체에서도 맞는 값이다. dimension의 규칙은
// ReadRenderTargetDesc와 같다.
ROCKS_TEXTURE_API void ReadRenderTargetAddress(const RenderTargetTexture& texture,
                                               TextureDimension dimension,
                                               TextureSamplerSettings& sampler) noexcept;

// desc로 만든 GPU 텍스처의 바이트 수다(모든 mip과 층, cube는 여섯 면). 만들 수 없는 크기나 형식이면
// 0이다. 함께 쓸 수 없는 조합(sRGB와 storage, 정수와 mip)은 막지 않는다 — 편집하는 동안에도 크기를
// 알린다.
ROCKS_TEXTURE_API uint64 RenderTargetBytes(const RenderTargetTextureDesc& desc) noexcept;

// 편집한 값을 쓸 수 있는 범위로 옮긴다: 크기와 층을 1과 상한 사이로 자르고(UE
// PostEditChangeProperty), srgb를 targetFormat에 맞춘다. sRGB와 storage처럼 함께 쓸 수 없는 조합은
// 고치지 않는다(쿠킹이 오류로 알린다). dimension의 규칙은 ReadRenderTargetDesc와 같다.
ROCKS_TEXTURE_API void NormalizeRenderTargetSettings(RenderTargetTexture& texture,
                                                     TextureDimension dimension) noexcept;

} // namespace rocks
