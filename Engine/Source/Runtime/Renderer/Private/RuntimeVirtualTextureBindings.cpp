#include <Renderer/RuntimeVirtualTextureBindings.h>

#include <Graphics/DeviceTypes.h>
#include <GraphicsTypes/PixelFormat.h>
#include <MaterialSchema/MaterialBindingNames.h>
#include <MaterialSchema/MaterialDoubleSplit.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RuntimeVirtualTextureSpace.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualTextureGpu.h>

namespace rocks::render {

static_assert(sizeof(RuntimeVirtualTextureConstants) ==
                  material::VirtualTextureConstantVectors * sizeof(Vec4),
              "the constant block matches the array the material source declares");

namespace {

// 0으로 채운 1 × 1 텍스처다.
Result<GraphTexture> CreateZeroTexture(RenderGraph& graph, graphics::PixelFormat format,
                                       const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = format;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return texture;
    }

    const uint8 zero[4] = {};
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, Span<const uint8>(zero, 4));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<GraphConstantBuffer>
CreateConstants(RenderGraph& graph, const RuntimeVirtualTextureConstants& constants) noexcept {
    return graph.CreateConstants(
        Span<const uint8>(reinterpret_cast<const uint8*>(&constants), sizeof(constants)),
        "RuntimeVirtualTextureConstants");
}

// 세계의 거리를 볼륨의 축을 따른 비율로 바꾼다.
Vec4 VolumeAxisOf(const Vec3d& axis, double size) noexcept {
    const Vec3d scaled = axis * (size > 0.0 ? 1.0 / size : 0.0);
    return Vec4(static_cast<float>(scaled.x), static_cast<float>(scaled.y),
                static_cast<float>(scaled.z), 0.0f);
}

} // namespace

RuntimeVirtualTextureConstants
MakeRuntimeVirtualTextureConstants(const VirtualTextureLookupConstants& lookup,
                                   const RuntimeVirtualTextureShape& shape) noexcept {
    const RuntimeVirtualTextureSpace space(shape.localToWorld);
    const RuntimeVirtualTextureSpace::HeightRange height = space.WorldHeight();
    const material::MaterialDoubleParts x = material::SplitMaterialDouble(space.origin.x);
    const material::MaterialDoubleParts y = material::SplitMaterialDouble(space.origin.y);
    const material::MaterialDoubleParts z = material::SplitMaterialDouble(space.origin.z);
    RuntimeVirtualTextureConstants constants;
    constants.lookup = lookup;
    constants.originTile = Vec4(x.tile, y.tile, z.tile, static_cast<float>(height.size));
    constants.originOffset = Vec4(x.offset, y.offset, z.offset, static_cast<float>(height.lowest));
    constants.axisU = VolumeAxisOf(space.axes[0], space.size.x);
    constants.axisV = VolumeAxisOf(space.axes[1], space.size.y);
    return constants;
}

RuntimeVirtualTextureBindings::RuntimeVirtualTextureBindings(Allocator& allocator) noexcept
    : entries_(allocator) {
}

void RuntimeVirtualTextureBindings::BeginGraph(uint64 frame) noexcept {
    CloseScene();
    if (hasGraph_ && graphFrame_ == frame) {
        return;
    }

    hasGraph_ = true;
    graphFrame_ = frame;
    empty_ = RuntimeVirtualTextureBinding{};
    boundCount_ = 0;
    emptyCount_ = 0;
}

void RuntimeVirtualTextureBindings::OpenScene(const SceneGpuFrame& frame,
                                              const RenderSceneId& scene,
                                              const RuntimeVirtualTextures& runtimeTextures,
                                              VirtualTextureGpu& textures) noexcept {
    CloseScene();
    frame_ = &frame;
    scene_ = scene;
    runtimeTextures_ = &runtimeTextures;
    textures_ = &textures;
}

void RuntimeVirtualTextureBindings::CloseScene() noexcept {
    entries_.Clear();
    frame_ = nullptr;
    runtimeTextures_ = nullptr;
    textures_ = nullptr;
}

Result<RuntimeVirtualTextureBinding>
RuntimeVirtualTextureBindings::Find(RenderGraph& graph, RenderVirtualTextureId texture,
                                    VirtualTextureContent content, bool isAdaptive) noexcept {
    using ResultType = Result<RuntimeVirtualTextureBinding>;
    bool isMismatched = false;
    if (frame_ != nullptr && !texture.IsNull()) {
        auto entry = Prepare(graph, texture);
        if (!entry) {
            return ResultType::Failure(entry.Error());
        }

        const Entry& found = *entry.Value();
        // 페이지 테이블의 배치가 다르면 셰이더가 엉뚱한 칸을 읽는다.
        isMismatched =
            found.binding.isBound && (found.content != content || found.isAdaptive != isAdaptive);
        if (found.binding.isBound && !isMismatched) {
            ++boundCount_;
            return ResultType::Success(found.binding);
        }
    }

    auto empty = Empty(graph);
    if (!empty) {
        return empty;
    }

    ++emptyCount_;
    RuntimeVirtualTextureBinding binding = empty.Value();
    binding.isMismatched = isMismatched;
    return ResultType::Success(binding);
}

Result<RuntimeVirtualTextureBinding>
RuntimeVirtualTextureBindings::Empty(RenderGraph& graph) noexcept {
    using ResultType = Result<RuntimeVirtualTextureBinding>;
    if (!empty_.constants.IsNull()) {
        return ResultType::Success(empty_);
    }

    auto pageTable =
        CreateZeroTexture(graph, graphics::PixelFormat::R32Uint, "EmptyVirtualTexturePageTable");
    if (!pageTable) {
        return ResultType::Failure(pageTable.Error());
    }

    auto layer =
        CreateZeroTexture(graph, graphics::PixelFormat::RGBA8Unorm, "EmptyVirtualTextureLayer");
    if (!layer) {
        return ResultType::Failure(layer.Error());
    }

    auto constants = CreateConstants(graph, RuntimeVirtualTextureConstants{});
    if (!constants) {
        return ResultType::Failure(constants.Error());
    }

    empty_.pageTable = pageTable.Value();
    for (GraphTexture& entry : empty_.layers) {
        entry = layer.Value();
    }

    empty_.constants = constants.Value();
    return ResultType::Success(empty_);
}

Result<const RuntimeVirtualTextureBindings::Entry*>
RuntimeVirtualTextureBindings::Prepare(RenderGraph& graph,
                                       RenderVirtualTextureId texture) noexcept {
    using ResultType = Result<const Entry*>;
    for (const Entry& entry : entries_) {
        if (entry.texture == texture) {
            return ResultType::Success(&entry);
        }
    }

    Entry entry;
    entry.texture = texture;
    const RuntimeVirtualTextureSurface* surface = runtimeTextures_->VisibleSurface(scene_, texture);
    if (surface != nullptr) {
        auto found = textures_->Binding(*frame_, runtimeTextures_->Visible(scene_, texture));
        if (!found) {
            return ResultType::Failure(found.Error());
        }

        if (found.Value().ready) {
            // 이 종류가 쓰지 않는 layer의 자리도 비워 두지 않는다.
            auto empty = Empty(graph);
            if (!empty) {
                return ResultType::Failure(empty.Error());
            }

            auto constants = CreateConstants(
                graph, MakeRuntimeVirtualTextureConstants(found.Value().constants, surface->shape));
            if (!constants) {
                return ResultType::Failure(constants.Error());
            }

            entry.content = surface->shape.values.content;
            entry.isAdaptive = surface->shape.values.isAdaptive;
            entry.binding.pageTable = found.Value().pageTable;
            for (uint32 layer = 0; layer < VirtualTextureMaxLayers; ++layer) {
                const GraphTexture& used = found.Value().layers[layer];
                entry.binding.layers[layer] = used.IsNull() ? empty.Value().layers[layer] : used;
            }

            entry.binding.constants = constants.Value();
            entry.binding.isBound = true;
        }
    }

    if (auto pushed = entries_.TryPushBack(entry); !pushed) {
        return ResultType::Failure(pushed.Error());
    }

    return ResultType::Success(&entries_.Last());
}

} // namespace rocks::render
