#include "LayeredRadiaSurfaceSelfTest.h"

#include "GBufferDTestDesc.h"
#include "LayeredVisualizeCases.h"
#include "RenderGraphTestRig.h"
#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <RenderData/MaterialEnums.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LayeredRadiaSurfaceGpu.h>
#include <Renderer/LayeredSurfaceTargets.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/LayeredSurfaceLayout.h>
#include <Shared/LayeredVisualizeLayout.h>
#include <stdio.h>

namespace sandbox {

namespace layered_radia_surface_test {

using namespace rocks;
using namespace rocks::render;

// 장면 텍스처는 격자보다 크고 view는 안쪽에 있다.
constexpr IntVec2 SceneSize{11, 6};
constexpr IntVec2 ViewMin{2, 3};
constexpr uint32 OutsideWord = 0x5A5A5A5Au;
constexpr usize SceneTexels = static_cast<usize>(SceneSize.x * SceneSize.y);
constexpr uint32 SliceCount =
    LayeredExtraWordSlice + LayeredVisualizeCase::MaxWords - LayeredTargetWords;
// GBuffer B의 metallic과 specular 자리에 넣는 값이다. 여러 겹 화소의 표면으로 옮기지 않는다.
constexpr uint32 StoredMetallic = 0x33;
constexpr uint32 StoredSpecular = 0x99;
constexpr uint32 StoredCustomData = 0xD1C2B3A4u;
// GBuffer B의 a에서 여러 겹 화소의 bit(Deferred/GBufferShadingModel.rsh)다.
constexpr uint32 LayeredPixelBit = 0x10;
// 법선은 팔면체 부호 11 bit와 10 bit UNORM을 지난다.
constexpr int32 NormalTolerance = 3;
constexpr int32 ByteTolerance = 1;

// 표면 하나의 텍셀 셋이다(RGB10A2, RGBA8 둘).
struct SurfaceTexels {
    uint32 a = 0;
    uint32 b = 0;
    uint32 d = 0;
};

uint32 Quantize(double value, uint32 largest) noexcept {
    return static_cast<uint32>(math::Clamp(value, 0.0, 1.0) * largest + 0.5);
}

uint32 PackNormal(const Vec3d& normal) noexcept {
    return Quantize(normal.x * 0.5 + 0.5, 1023) | Quantize(normal.y * 0.5 + 0.5, 1023) << 10 |
           Quantize(normal.z * 0.5 + 0.5, 1023) << 20;
}

uint32 PackSurface(uint32 metallic, uint32 specular, double roughness, uint32 model) noexcept {
    return metallic | specular << 8 | Quantize(roughness, 255) << 16 | model << 24;
}

// slab이 있는 배치인가다. 나머지는 GBuffer 모델 하나라 여러 겹 화소가 아니다.
bool IsSlab(uint32 kind) noexcept {
    return kind != LayeredKindNone && (kind < LayeredKindWater || kind > LayeredKindToon);
}

// 산란 종류와 clear coat가 정하는 모델이다.
ShadingModel ModelOf(uint32 kind) noexcept {
    switch (kind) {
    case LayeredVisualizeKindDedicated + LayeredDedicatedClearCoat:
        return ShadingModel::ClearCoat;
    case LayeredVisualizeKindDedicated + LayeredDedicatedWrap:
        return ShadingModel::Subsurface;
    case LayeredVisualizeKindDedicated + LayeredDedicatedProfile:
        return ShadingModel::SubsurfaceProfile;
    case LayeredVisualizeKindDedicated + LayeredDedicatedTwoSidedWrap:
        return ShadingModel::TwoSidedFoliage;
    default:
        return ShadingModel::DefaultLit;
    }
}

// 화소가 갖고 들어가는 GBuffer다.
SurfaceTexels StoredTexels(const LayeredVisualizeCase& drawn) noexcept {
    if (drawn.kind == LayeredKindNone) {
        return SurfaceTexels{};
    }

    const uint32 model =
        static_cast<uint32>(ShadingModel::DefaultLit) | (IsSlab(drawn.kind) ? LayeredPixelBit : 0u);
    // a의 물체별 값은 여러 겹 화소의 표면으로 옮기지 않는다.
    return SurfaceTexels{PackNormal(drawn.topNormal) | 1u << 30,
                         PackSurface(StoredMetallic, StoredSpecular, drawn.topRoughness, model),
                         StoredCustomData};
}

// 번호 closure의 표면이 보여야 하는 값이다.
SurfaceTexels ExpectedTexels(const LayeredVisualizeCase& drawn, uint32 closure) noexcept {
    if (!IsSlab(drawn.kind)) {
        return closure == 0 ? StoredTexels(drawn) : SurfaceTexels{};
    }

    if (closure >= drawn.closures) {
        return SurfaceTexels{};
    }

    const ShadingModel model = ModelOf(drawn.kind);
    SurfaceTexels texels;
    texels.a = PackNormal(drawn.normals[closure]);
    texels.b = PackSurface(0, 0, drawn.roughness[closure], static_cast<uint32>(model));
    if (model == ShadingModel::ClearCoat) {
        // 사례의 coat는 전부 덮고, 거칠기는 최상층의 것이며, 아래 법선의 부호는 128이다.
        texels.d = 255u | Quantize(drawn.topRoughness, 255) << 8 | 128u << 16 | 128u << 24;
    }

    return texels;
}

bool HasFields(uint32 actual, uint32 expected, uint32 bits, uint32 count,
               int32 tolerance) noexcept {
    const uint32 mask = (1u << bits) - 1u;
    bool same = true;
    for (uint32 field = 0; field < count; ++field) {
        const int32 a = static_cast<int32>(actual >> (field * bits) & mask);
        const int32 b = static_cast<int32>(expected >> (field * bits) & mask);
        same = same && math::Abs(a - b) <= tolerance;
    }

    return same;
}

class Run {
public:
    Run(RenderGraphTestRig& rig, ShaderSet& shaders) noexcept
        : rig_(rig), shaders_(shaders), surfaces_(rig.allocator) {
        for (uint32 index = 0; index < LayeredVisualizeCaseCount; ++index) {
            cases_[index] = MakeLayeredVisualizeCase(index);
        }
    }

    bool Open() noexcept {
        const bool opened = surfaces_.Open(shaders_).IsOk();
        rig_.Check(opened, "the closure surface shaders open");
        return opened;
    }

    void Compare(bool customData) noexcept {
        RenderHandle targets[LayeredMaxClosures][SlotCount] = {};
        if (!Draw(customData, targets)) {
            return;
        }

        const uint32 slots = customData ? SlotCount : SlotCount - 1;
        for (uint32 closure = 0; closure < LayeredMaxClosures; ++closure) {
            Array<uint32> texels[SlotCount] = {Array<uint32>(rig_.allocator),
                                               Array<uint32>(rig_.allocator),
                                               Array<uint32>(rig_.allocator)};
            bool read = true;
            for (uint32 slot = 0; slot < slots; ++slot) {
                read = texels[slot].TryResize(SceneTexels).IsOk() &&
                       rig_.ReadTexture(targets[closure][slot],
                                        Span<uint8>(reinterpret_cast<uint8*>(texels[slot].Data()),
                                                    SceneTexels * sizeof(uint32))) &&
                       read;
            }

            if (read) {
                CompareClosure(closure, texels, customData);
            }
        }
    }

private:
    static constexpr uint32 SlotCount = 3;

    // 장면 텍스처의 설명이다. 장이 하나면 배열이 아니다.
    static graphics::TextureDesc SceneDesc(graphics::PixelFormat format, uint32 slices) noexcept {
        graphics::TextureDesc desc;
        desc.width = static_cast<uint32>(SceneSize.x);
        desc.height = static_cast<uint32>(SceneSize.y);
        desc.format = format;
        desc.usage = graphics::TextureUsage::Sampled;
        if (slices > 1) {
            desc.dimension = graphics::TextureDimension::Texture2DArray;
            desc.arraySize = slices;
        }

        return desc;
    }

    // 화소마다 한 값인 텍스처를 올린다. 자리는 (slice, 사례)다. view 밖은 OutsideWord다.
    template <class ValueOf>
    GraphTexture Upload(RenderGraph& graph, const graphics::TextureDesc& desc, const char* name,
                        ValueOf valueOf) noexcept {
        Array<uint32> texels(rig_.allocator);
        if (!texels.TryResize(SceneTexels * desc.arraySize)) {
            rig_.Check(false, name);
            return GraphTexture{};
        }

        for (usize index = 0; index < texels.Size(); ++index) {
            const int32 drawn = CaseAt(index % SceneTexels);
            texels[index] = drawn < 0 ? OutsideWord
                                      : valueOf(static_cast<uint32>(index / SceneTexels),
                                                cases_[static_cast<usize>(drawn)]);
        }

        auto texture = graph.CreateTexture(desc, name);
        const bool uploaded =
            texture &&
            graph
                .UploadTexture(texture.Value(), 0,
                               Span<const uint8>(reinterpret_cast<const uint8*>(texels.Data()),
                                                 texels.Size() * sizeof(uint32)))
                .IsOk();
        rig_.Check(uploaded, name);
        return uploaded ? texture.Value() : GraphTexture{};
    }

    // 텍셀의 사례 번호다. view 밖이면 음수다.
    static int32 CaseAt(usize texel) noexcept {
        const int32 place = static_cast<int32>(texel);
        const IntVec2 inside(place % SceneSize.x - ViewMin.x, place / SceneSize.x - ViewMin.y);
        const bool drawn = inside.x >= 0 && inside.y >= 0 && inside.x < LayeredVisualizeGrid.x &&
                           inside.y < LayeredVisualizeGrid.y;
        return drawn ? inside.y * LayeredVisualizeGrid.x + inside.x : -1;
    }

    bool FillInputs(RenderGraph& graph, bool customData,
                    LayeredRadiaSurfaceInputs& inputs) noexcept {
        inputs.layeredSurface =
            Upload(graph, SceneDesc(LayeredSurfaceFormat, SliceCount), "LayeredRadiaTestWords",
                   [](uint32 slice, const LayeredVisualizeCase& drawn) noexcept {
                       // 산란 데이터의 장은 읽지 않는다.
                       if (slice >= LayeredScatterSlice && slice < LayeredExtraWordSlice) {
                           return OutsideWord;
                       }

                       const uint32 word =
                           slice < LayeredTargetWords ? slice : slice - LayeredScatterWords;
                       return word < drawn.wordCount ? drawn.words[word] : 0u;
                   });
        inputs.gbuffer.gbufferA =
            Upload(graph, SceneDesc(RendererGBufferAFormat, 1), "LayeredRadiaTestGBufferA",
                   [](uint32, const LayeredVisualizeCase& drawn) noexcept {
                       return StoredTexels(drawn).a;
                   });
        inputs.gbuffer.gbufferB =
            Upload(graph, SceneDesc(RendererGBufferBFormat, 1), "LayeredRadiaTestGBufferB",
                   [](uint32, const LayeredVisualizeCase& drawn) noexcept {
                       return StoredTexels(drawn).b;
                   });
        if (customData) {
            inputs.gbuffer.gbufferD = Upload(
                graph, GBufferDTestDesc(SceneDesc(RendererGBufferDFormat, 1)),
                "LayeredRadiaTestGBufferD", [](uint32, const LayeredVisualizeCase& drawn) noexcept {
                    return StoredTexels(drawn).d;
                });
        }

        inputs.bufferSize = SceneSize;
        inputs.viewRectMin = ViewMin;
        inputs.viewRectSize = LayeredVisualizeGrid;
        return !inputs.layeredSurface.IsNull() && !inputs.gbuffer.gbufferA.IsNull() &&
               !inputs.gbuffer.gbufferB.IsNull() &&
               (!customData || !inputs.gbuffer.gbufferD.IsNull());
    }

    bool Draw(bool customData, RenderHandle (&targets)[LayeredMaxClosures][SlotCount]) noexcept {
        Array<RenderHandle> retired(rig_.allocator);
        RenderGraph graph(rig_.Desc());
        const SceneGpuFrame frame{rig_.device, rig_.handles, graph, rig_.cache, shaders_, retired};
        LayeredRadiaSurfaceInputs inputs;
        LayeredRadiaSurfaces surfaces;
        bool built = FillInputs(graph, customData, inputs) &&
                     surfaces_.AddPasses(frame, inputs, LayeredMaxClosures, surfaces).IsOk();
        rig_.Check(!built || surfaces.count == LayeredMaxClosures, "every closure has a surface");
        for (uint32 closure = 0; built && closure < LayeredMaxClosures; ++closure) {
            const RadiaGBufferSurface& surface = surfaces.closures[closure];
            const GraphTexture slots[SlotCount] = {surface.gbufferA, surface.gbufferB,
                                                   surface.gbufferD};
            rig_.Check(surface.gbufferD.IsNull() == !customData,
                       "the surface has GBuffer D exactly when the view has it");
            for (uint32 slot = 0; built && slot < SlotCount; ++slot) {
                if (slots[slot].IsNull()) {
                    continue;
                }

                auto exported =
                    graph.ExportTexture(slots[slot], graphics::ResourceAccess::CopySource);
                built = exported.IsOk();
                targets[closure][slot] = built ? exported.Value() : RenderHandle{};
            }
        }

        return rig_.Execute(graph, built, "the closure surface graph executes");
    }

    void CompareClosure(uint32 closure, const Array<uint32> (&texels)[SlotCount],
                        bool customData) noexcept {
        bool same = true;
        for (usize index = 0; index < SceneTexels; ++index) {
            const int32 place = CaseAt(index);
            // view 밖은 지운 값이다.
            const SurfaceTexels expected =
                place < 0 ? SurfaceTexels{}
                          : ExpectedTexels(cases_[static_cast<usize>(place)], closure);
            const uint32 a = texels[0][index];
            const uint32 b = texels[1][index];
            const uint32 d = customData ? texels[2][index] : 0u;
            // 여러 겹이 아닌 화소는 그대로라 물체별 값(a의 위 2 bit)도 같다.
            const bool matches =
                HasFields(a, expected.a, 10, 3, NormalTolerance) && a >> 30 == expected.a >> 30 &&
                HasFields(b, expected.b, 8, 3, ByteTolerance) && b >> 24 == expected.b >> 24 &&
                (!customData || HasFields(d, expected.d, 8, 4, ByteTolerance));
            if (!matches) {
                printf("    closure %u, %s, texel %zu: GPU A %08X B %08X D %08X expected A %08X B "
                       "%08X D %08X\n",
                       closure, place < 0 ? "outside" : cases_[static_cast<usize>(place)].name,
                       index, a, b, d, expected.a, expected.b, expected.d);
            }

            same = same && matches;
        }

        rig_.Check(same, "every pixel has the surface of its closure");
    }

    RenderGraphTestRig& rig_;
    ShaderSet& shaders_;
    LayeredRadiaSurfaceGpu surfaces_;
    LayeredVisualizeCase cases_[LayeredVisualizeCaseCount];
};

} // namespace layered_radia_surface_test

rocks::uint32 RunLayeredRadiaSurfaceChecks(const char* name, rocks::graphics::Device& device,
                                           rocks::Allocator& allocator) noexcept {
    using namespace layered_radia_surface_test;
    RenderGraphTestRig rig(device, allocator, name, "layered closure surfaces for Radia");
    ShaderSet* const set = shaders::ActiveSet();
    if (set == nullptr) {
        rig.Check(false, "the active engine shader set is ready");
        return rig.Finish();
    }

    // 렌더러는 다층 저장의 해독 셰이더가 있으면 이 셰이더도 있어야 한다고 본다.
    const auto layered =
        set->FindEntry(LayeredGBufferResolvePixelType.hash, rocks::shader::NoVertexInputType);
    if (!layered && layered.Error() == ErrorCode::NotFound) {
        printf("  [SKIP] %s layered closure surfaces for Radia (the shader set does not store "
               "layered surfaces)\n",
               name);
        return 0;
    }

    {
        Run run(rig, *set);
        if (run.Open()) {
            run.Compare(true);
            run.Compare(false);
        }
    }

    return rig.Finish();
}

} // namespace sandbox
