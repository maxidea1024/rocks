#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Graphics/Device.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <RenderBase/RenderHandle.h>
#include <UiRender/DrawBatchRenderer.h>
#include <UiRender/UiMaterialPass.h>
#include <UiRender/UiMaterialTable.h>
#include <UiRender/UiShaderTypes.h>

// UiLaneRenderer의 머티리얼 GPU 상태다(Docs/Design/UiToolkit 41.11절 b3b 3·4·6항). 렌더 lane
// 전용이고 UiLaneRenderer.cpp·UiLaneRendererMaterials.cpp만 쓴다.
namespace rocks::ui::detail {

// 머티리얼 단계(정점·픽셀) 수와 순서다.
inline constexpr uint32 UiMaterialStageCount = 2;
inline constexpr graphics::ShaderStage UiMaterialStages[UiMaterialStageCount] = {
    graphics::ShaderStage::Vertex, graphics::ShaderStage::Pixel};

// 셰이더에 없는 slot 표지다.
inline constexpr uint32 NoUiMaterialSlot = NumericLimits<uint32>::Max();

// noise 시스템 텍스처의 수, 순서, 이름이다(RenderBase/UiMaterialShaders.h).
using render::UiMaterialNoiseCount;
using render::UiMaterialNoiseSamplerNames;
using render::UiMaterialNoiseTextureNames;

// 머티리얼 id 하나의 GPU 자원이다(revision마다 다시 만든다).
struct UiMaterialGpuState {
    explicit UiMaterialGpuState(Allocator& allocator) noexcept : textures(allocator) {
    }

    UiMaterialId id{};
    uint64 revision = 0;
    // 만들기에 성공했다(실패면 이 revision 동안 Tint다).
    bool ready = false;
    graphics::ConstantBufferHandle constants{};
    // artifact 컬렉션 slot마다의 기본값이다(읽지 않는 slot은 비었다).
    graphics::ConstantBufferHandle collections[material::MaxMaterialCollections];
    // artifact 텍스처 slot마다의 렌더 handle이다(빈 handle은 흰 텍스처).
    Array<render::RenderHandle> textures;
};

// 파이프라인 키다(41.11절 10항).
struct UiMaterialPipelineKey {
    uint64 bundleId = 0;
    UiMaterialShape shape = UiMaterialShape::Default;
    BlendMode blend = BlendMode::Opaque;
    UiMaterialTargetKind target = UiMaterialTargetKind::Window;
    graphics::PixelFormat format = graphics::PixelFormat::RGBA8UnormSrgb;
    // 셰이더가 결과를 sRGB로 부호화한다(감마 대상이고 명령이 noEncode가 아님 — 53.8절 4항).
    bool outputGamma = false;
    // stencil pass면 Ignore(zone 없는 명령)·Equal(zone 명령)과 pass 깊이 형식이다(45.7절 SH-F4b).
    UiStencilMode stencil = UiStencilMode::None;
    graphics::PixelFormat depthFormat = graphics::PixelFormat::Unknown;

    friend bool operator==(const UiMaterialPipelineKey&,
                           const UiMaterialPipelineKey&) noexcept = default;
};

// 파이프라인 하나와 그 셰이더 slot이다.
struct UiMaterialPipeline {
    explicit UiMaterialPipeline(Allocator& allocator) noexcept : textureSlots(allocator) {
    }

    UiMaterialPipelineKey key;
    graphics::PipelineHandle pipeline{};
    // 만들기에 실패했다(셰이더 교체·Close까지 다시 만들지 않는다).
    bool failed = false;
    uint32 constantSlots[UiMaterialStageCount] = {NoUiMaterialSlot, NoUiMaterialSlot};
    // 셰이더가 읽는 파라미터 컬렉션 상수의 slot이다([컬렉션][단계]).
    uint32 collectionSlots[material::MaxMaterialCollections][UiMaterialStageCount] = {
        {NoUiMaterialSlot, NoUiMaterialSlot}, {NoUiMaterialSlot, NoUiMaterialSlot}};
    static_assert(material::MaxMaterialCollections == 2 && UiMaterialStageCount == 2,
                  "the slot initializers list every collection and stage");
    uint32 wrapSlots[UiMaterialStageCount] = {NoUiMaterialSlot, NoUiMaterialSlot};
    uint32 clampSlots[UiMaterialStageCount] = {NoUiMaterialSlot, NoUiMaterialSlot};
    // 텍스처 slot k의 단계 s slot은 [k * UiMaterialStageCount + s]다.
    Array<uint32> textureSlots;
    // noise 시스템 텍스처·샘플러 slot이다([noise][단계] — 셰이더가 LUT Noise를 쓸 때만 있다).
    uint32 noiseTextureSlots[UiMaterialNoiseCount][UiMaterialStageCount] = {
        {NoUiMaterialSlot, NoUiMaterialSlot}, {NoUiMaterialSlot, NoUiMaterialSlot}};
    uint32 noiseSamplerSlots[UiMaterialNoiseCount][UiMaterialStageCount] = {
        {NoUiMaterialSlot, NoUiMaterialSlot}, {NoUiMaterialSlot, NoUiMaterialSlot}};
    // 어느 단계든 noise 텍스처 slot이 있다.
    bool usesNoise = false;
};

// 머티리얼 명령이 묶을 텍스처 하나다(그래프 arena).
struct UiMaterialTextureBinding {
    graphics::ShaderStage stage = graphics::ShaderStage::Pixel;
    uint32 slot = 0;
    graphics::TextureHandle texture{};
    // 같은 그래프 표면 pass 타깃이면 읽기 접근을 선언한다(흰 텍스처는 빈 handle).
    render::RenderHandle handle{};
};

// 머티리얼 명령 하나를 그릴 값이다(그래프 arena — 기록 함수는 이 값만 본다, 41.11절 8항).
struct UiMaterialBinding {
    UiMaterialChoice choice = UiMaterialChoice::Wait;
    graphics::PipelineHandle pipeline{};
    graphics::ConstantBufferHandle constants{};
    uint32 constantSlots[UiMaterialStageCount] = {NoUiMaterialSlot, NoUiMaterialSlot};
    graphics::ConstantBufferHandle collections[material::MaxMaterialCollections];
    uint32 collectionSlots[material::MaxMaterialCollections][UiMaterialStageCount] = {
        {NoUiMaterialSlot, NoUiMaterialSlot}, {NoUiMaterialSlot, NoUiMaterialSlot}};
    uint32 wrapSlots[UiMaterialStageCount] = {NoUiMaterialSlot, NoUiMaterialSlot};
    uint32 clampSlots[UiMaterialStageCount] = {NoUiMaterialSlot, NoUiMaterialSlot};
    // noise 샘플러 slot이다(텍스처는 textures에 함께 든다 — 41.17절 5항).
    uint32 noiseSamplerSlots[UiMaterialNoiseCount][UiMaterialStageCount] = {
        {NoUiMaterialSlot, NoUiMaterialSlot}, {NoUiMaterialSlot, NoUiMaterialSlot}};
    const UiMaterialTextureBinding* textures = nullptr;
    uint32 textureCount = 0;
    // 머티리얼 시간을 0으로 준다(UiMaterialDesc::freezeTime).
    bool freezeTime = false;
    // 판정은 Draw인데 장치 텍스처를 풀지 못해 건너뛴다(choice는 Wait — 기다림으로 세지 않는다).
    bool unresolved = false;
};

// 로그를 남긴 id다(id마다 한 번 — 41.11절 b3b 7항).
struct UiMaterialReport {
    UiMaterialId id{};
    // 프레임이 모르는 id다.
    bool unknown = false;
    // Tint로 그렸다.
    bool tint = false;
    // 장치 텍스처를 풀지 못해 건너뛰었다.
    bool unresolved = false;
};

// UiLaneRenderer가 소유하는 머티리얼 GPU 캐시다.
struct UiMaterialGpuCache {
    explicit UiMaterialGpuCache(Allocator& allocator) noexcept
        : states(allocator), pipelines(allocator), reports(allocator) {
    }

    Array<UiMaterialGpuState> states;
    Array<UiMaterialPipeline> pipelines;
    Array<UiMaterialReport> reports;
    // 없음 칸의 흰 텍스처다(처음 쓸 때 만든다).
    graphics::TextureHandle white{};
    bool whiteFailed = false;
    // Project 집합 없음 Warning을 남겼다(렌더러 전체 한 줄).
    bool noProjectReported = false;
    // noise 시스템 텍스처 없음 Error를 남겼다(빠진 동안 한 줄, 다시 묶으면 지운다 — 41.17절 6항).
    bool noiseReported = false;
    // GPU 상태 칸을 늘리지 못한 Error를 남겼다(성공하면 다시 남길 수 있다).
    bool allocationReported = false;
};

// 머티리얼 명령 하나를 기록한다(41.11절 b3b 11항): 루트 상수 → 단계별 상수 버퍼·공유 샘플러 →
// 텍스처 → 그리기 → 공유 샘플러 slot 지움. 파이프라인은 호출자가 먼저 정한다. 공유 샘플러 값
// 묶기가 실패하거나 셰이더가 읽는 컬렉션의 버퍼가 없으면 그리지 않고(slot은 지운다) 거짓을
// 돌려준다(호출자가 pass마다 한 번 로그).
bool RecordUiMaterialDraw(graphics::CommandContext& commands, const UiMaterialBinding& binding,
                          const UiMaterialConstants& constants, uint32 indexCount,
                          uint32 firstIndex) noexcept;

} // namespace rocks::ui::detail
