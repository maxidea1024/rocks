#include <Graphics/ShaderBindings.h>

#include <ShaderCore/ShaderFormatTypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

// backend 공용 쿠킹 셰이더 처리(Docs/Design/ShaderSystem 16.1절 SH2e2 메모)다. 규칙은 공개 헤더
// 주석을 따른다.
namespace rocks::graphics {

namespace shader_bindings_detail {

using shader::ShaderComponentType;
using shader::ShaderResourceKind;
using shader::ShaderResourceShape;

constexpr char SamplerSuffix[] = "Sampler";

uint32 StageBit(ShaderStage stage) noexcept {
    switch (stage) {
    case ShaderStage::Vertex:
        return shader::ShaderStageVertex;
    case ShaderStage::Pixel:
        return shader::ShaderStagePixel;
    case ShaderStage::Compute:
        return shader::ShaderStageCompute;
    }

    return 0;
}

Result<void> Reject(char (&error)[PipelineSlotErrorBytes], const char* format, ...) noexcept
    __attribute__((format(printf, 2, 3)));

Result<void> Reject(char (&error)[PipelineSlotErrorBytes], const char* format, ...) noexcept {
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(error, sizeof(error), format, arguments);
    va_end(arguments);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> Fail(const char** reason, const char* text) noexcept {
    if (reason != nullptr) {
        *reason = text;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool IsTextureShape(ShaderResourceShape shape) noexcept {
    return shape >= ShaderResourceShape::Texture1D &&
           shape <= ShaderResourceShape::TextureCubeArray;
}

PixelShaderType PixelTypeOf(ShaderComponentType component) noexcept {
    return PixelShaderTypeOf(component);
}

constexpr char SharedWrapSamplerName[] = "SharedWrapSampler";
constexpr char SharedClampSamplerName[] = "SharedClampSampler";

// 텍스처를 샘플링하는 샘플러의 위치다: 자기 샘플러(<texture>Sampler), 아니면 값 1 출처의 공유
// 샘플러. 없으면 NoPairedSlot이다.
uint16 TextureSamplerSlot(const shader::ShaderBindingLayout& layout,
                          const shader::ShaderBindingResource& texture) noexcept {
    constexpr usize SuffixBytes = sizeof(SamplerSuffix) - 1;
    char own[shader::MaxShaderBindingNameBytes + SuffixBytes] = {};
    const usize bytes = texture.name.ByteCount();
    if (bytes <= shader::MaxShaderBindingNameBytes) {
        memcpy(own, texture.name.Data(), bytes);
        memcpy(own + bytes, SamplerSuffix, SuffixBytes);
        if (auto slot = FindSamplerSlot(layout, StringView(own, bytes + SuffixBytes))) {
            return static_cast<uint16>(slot.Value());
        }
    }

    const char* shared = nullptr;
    if (texture.samplerSource == shader::ShaderSamplerSource::SharedWrap) {
        shared = SharedWrapSamplerName;
    } else if (texture.samplerSource == shader::ShaderSamplerSource::SharedClamp) {
        shared = SharedClampSamplerName;
    }

    if (shared != nullptr) {
        if (auto slot = FindSamplerSlot(layout, StringView(shared))) {
            return static_cast<uint16>(slot.Value());
        }
    }

    return NoPairedSlot;
}

// 이름이 slot 표 names[0..count)의 몇 번째인가(없으면 -1).
int32 FindName(const StringView (&names)[MaxPipelineNamedSlots], StringView name) noexcept {
    for (uint32 slot = 0; slot < MaxPipelineNamedSlots; ++slot) {
        if (!names[slot].IsEmpty() && names[slot] == name) {
            return static_cast<int32>(slot);
        }
    }

    return -1;
}

int NameLength(StringView name) noexcept {
    return static_cast<int>(name.ByteCount());
}

} // namespace shader_bindings_detail

using namespace shader_bindings_detail;

const char* ShaderStageName(ShaderStage stage) noexcept {
    switch (stage) {
    case ShaderStage::Vertex:
        return "vertex";
    case ShaderStage::Pixel:
        return "pixel";
    case ShaderStage::Compute:
        return "compute";
    }

    return "unknown";
}

DeviceShaderCode::DeviceShaderCode(Allocator& allocator) noexcept
    : code_(allocator), layoutBytes_(allocator), headerBytes_(allocator), layout_(allocator),
      header_(allocator) {
}

Result<void> DeviceShaderCode::Load(const ShaderCodeDesc& desc, ShaderCodeKind expected,
                                    const char** reason) noexcept {
    if (desc.kind != expected) {
        return Fail(reason, "shader code kind is not the one this device takes");
    }

    if (desc.code.IsEmpty() || (desc.kind == ShaderCodeKind::Spirv && desc.code.Size() % 4 != 0)) {
        return Fail(reason, "shader code is empty (or SPIR-V is not whole 32-bit words)");
    }

    const bool essl = desc.kind == ShaderCodeKind::Essl;
    if (essl == desc.glesBindingHeader.IsEmpty()) {
        return Fail(reason, "the GLES binding header is required for ESSL and only for ESSL");
    }

    if (desc.waveSize != 0 &&
        (desc.waveSize != RequiredWaveSize || desc.stage != ShaderStage::Compute)) {
        return Fail(reason, "the wave size must be 32, and only a compute shader can set it");
    }

    if (!code_.TryAppend(desc.code) || !layoutBytes_.TryAppend(desc.bindingLayout) ||
        !headerBytes_.TryAppend(desc.glesBindingHeader)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    stage_ = desc.stage;
    waveSize_ = desc.waveSize;
    const uint32 stageBit = StageBit(desc.stage);
    const shader::ShaderReadStatus layout =
        shader::DecodeShaderBindingLayout(layoutBytes_.View(), layout_);
    if (!layout) {
        return Fail(reason, layout.reason);
    }

    if (layout_.stage != stageBit) {
        return Fail(reason, "shader binding layout stage differs from the shader stage");
    }

    if (essl) {
        const shader::ShaderReadStatus header =
            shader::DecodeShaderGlesBindingHeader(headerBytes_.View(), header_);
        if (!header) {
            return Fail(reason, header.reason);
        }

        if (header_.stage != stageBit) {
            return Fail(reason, "GLES binding header stage differs from the shader stage");
        }
    }

    return Result<void>::Success();
}

Result<ShaderHandle> DeviceShaderTable::Create(const ShaderCodeDesc& desc, ShaderCodeKind expected,
                                               const char** reason) noexcept {
    auto code = SharedPtr<DeviceShaderCode>::TryMake(allocator_, allocator_);
    if (!code) {
        return Result<ShaderHandle>::Failure(code.Error());
    }

    if (auto loaded = code.Value()->Load(desc, expected, reason); !loaded) {
        return Result<ShaderHandle>::Failure(loaded.Error());
    }

    auto added = shaders_.TryAdd(SharedPtr<const DeviceShaderCode>(Move(code.Value())));
    if (!added) {
        return Result<ShaderHandle>::Failure(added.Error());
    }

    return Result<ShaderHandle>::Success(ShaderHandle{added.Value()});
}

void DeviceShaderTable::Clear() noexcept {
    shaders_.Clear();
}

Result<void> ResolvePipelineSlots(Span<const DeviceShaderCode* const> stages,
                                  const PipelineBindingNames& names, uint32 drawConstantBytes,
                                  PipelineSlots& out,
                                  char (&error)[PipelineSlotErrorBytes]) noexcept {
    out = PipelineSlots{};
    if (stages.Size() > 2) {
        return Reject(error, "a pipeline has at most two shader stages");
    }

    for (usize index = 0; index < stages.Size(); ++index) {
        const DeviceShaderCode& code = *stages[index];
        const ShaderStage stage = code.Stage();
        const char* stageName = ShaderStageName(stage);
        const shader::ShaderBindingLayout& layout = code.Layout();
        out.rootConstantBytes[index] = layout.rootConstantBytes;
        uint32 textures = 0;
        uint32 samplers = 0;
        if (layout.rootConstantBytes > drawConstantBytes) {
            return Reject(error,
                          "%s shader reads %u bytes of draw constants but the pipeline declares "
                          "drawConstantBytes %u",
                          stageName, layout.rootConstantBytes, drawConstantBytes);
        }

        for (const shader::ShaderBindingResource& resource : layout.resources) {
            const StringView name = resource.name;
            PipelineSlotBinding binding;
            binding.stage = stage;
            binding.kind = resource.kind;
            binding.shape = resource.shape;
            binding.component = resource.component;
            binding.location = resource.slot;
            const bool compute = stage == ShaderStage::Compute;
            bool fits = false;
            const char* why = "is not in the pipeline binding names";
            switch (resource.kind) {
            case ShaderResourceKind::ConstantBuffer:
                // 이름 표 밖이다: 값 1 slot이 곧 SetConstantBuffer의 slot이다(9.11절 3항).
                if (!AddConstantBufferSlot(out.constantSlots, stage, resource.slot,
                                           resource.constantBufferBytes)) {
                    return Reject(error,
                                  "%s shader constant buffer %.*s uses slot %u or %u bytes outside "
                                  "the constant buffer rules (slots 0-%u, 16-byte multiples up to "
                                  "%u bytes)",
                                  stageName, NameLength(name), name.Data(), resource.slot,
                                  resource.constantBufferBytes, MaxConstantBufferSlots - 1,
                                  MaxConstantBufferBytes);
                }

                continue;
            case ShaderResourceKind::SampledTexture: {
                if (++textures > MaxStageTextures) {
                    why = "exceeds MaxStageTextures shader resource views in one stage";
                    break;
                }

                if (IsTextureShape(resource.shape)) {
                    // 텍스처는 이름 표 없이 값 1 slot으로 받는다(RenderBase 9.13절 1항).
                    binding.role = PipelineSlotRole::Texture;
                    binding.pair = TextureSamplerSlot(layout, resource);
                    fits = resource.slot < MaxResourceSlots;
                    why = "uses a texture slot outside MaxResourceSlots";
                    break;
                }

                const int32 slot = FindName(names.bufferViews, name);
                if (slot < 0) {
                    break;
                }

                binding.role = PipelineSlotRole::BufferView;
                binding.slot = static_cast<uint8>(slot);
                fits = resource.shape == ShaderResourceShape::TypedBuffer &&
                       AddDrawBufferSlot(out.bufferSlots, static_cast<uint32>(slot),
                                         BufferViewKind::Typed, PixelTypeOf(resource.component));
                why = "is named as a buffer view but is not a typed buffer, or another stage reads "
                      "that slot as a different kind";
                break;
            }

            case ShaderResourceKind::Sampler: {
                if (++samplers > MaxStageSamplers) {
                    why = "exceeds MaxStageSamplers samplers in one stage";
                    break;
                }

                if (resource.slot >= MaxResourceSlots) {
                    why = "uses a sampler slot outside MaxResourceSlots";
                    break;
                }

                if (resource.sharedSampler) {
                    binding.role = PipelineSlotRole::SharedSampler;
                    fits = true;
                    break;
                }

                // 자기 샘플러는 같은 단계의 짝 텍스처(X ↔ XSampler)와 잇는다.
                binding.role = PipelineSlotRole::Sampler;
                constexpr usize SuffixBytes = sizeof(SamplerSuffix) - 1;
                if (name.ByteCount() > SuffixBytes &&
                    memcmp(name.Data() + name.ByteCount() - SuffixBytes, SamplerSuffix,
                           SuffixBytes) == 0) {
                    auto texture = FindTextureSlot(
                        layout, StringView(name.Data(), name.ByteCount() - SuffixBytes));
                    if (texture) {
                        binding.pair = static_cast<uint16>(texture.Value());
                        fits = true;
                    }
                }

                why = "is neither a shared sampler nor the sampler of a texture in the same stage "
                      "(<texture>Sampler)";
                break;
            }

            case ShaderResourceKind::StorageBufferRead: {
                const int32 slot = FindName(names.bufferViews, name);
                if (slot < 0) {
                    break;
                }

                const bool structured = resource.shape == ShaderResourceShape::StructuredBuffer;
                BufferViewKind kind = structured ? BufferViewKind::Structured : BufferViewKind::Raw;
                if (resource.shape == ShaderResourceShape::AccelerationStructure) {
                    kind = BufferViewKind::AccelerationStructure;
                }

                binding.role = PipelineSlotRole::BufferView;
                binding.slot = static_cast<uint8>(slot);
                fits = AddDrawBufferSlot(out.bufferSlots, static_cast<uint32>(slot), kind,
                                         PixelShaderType::None,
                                         structured ? resource.structureStride : 0u);
                why = "is read as a different buffer kind by another stage";
                break;
            }

            case ShaderResourceKind::StorageBufferReadWrite:
            case ShaderResourceKind::StorageImage: {
                if (stage == ShaderStage::Pixel &&
                    resource.kind == ShaderResourceKind::StorageBufferReadWrite &&
                    name == StringView(PixelDebugBufferName)) {
                    out.debugBuffer = true;
                    continue;
                }

                const bool texture = IsTextureShape(resource.shape);
                // 그래픽 단계 UAV는 PS storage image만이다(ShaderSystem 7.2절 13항 개정 88 —
                // 워커가 pixelStorage 요구 타입에만 허용한다).
                if (!compute && (stage != ShaderStage::Pixel || !texture ||
                                 resource.kind != ShaderResourceKind::StorageImage)) {
                    why = "is a UAV in a graphics stage (only pixel shader storage textures may "
                          "write outside compute)";
                    break;
                }

                if (!compute) {
                    out.pixelWriteTextures = true;
                }

                const int32 slot = texture ? FindName(names.writableTextures, name)
                                           : FindName(names.writableBuffers, name);
                if (slot < 0) {
                    break;
                }

                const uint32 bit = 1u << slot;
                binding.slot = static_cast<uint8>(slot);
                if (texture) {
                    binding.role = PipelineSlotRole::WritableTexture;
                    fits = (out.writeSlots.usedMask & bit) == 0 && (out.writeTextures & bit) == 0;
                    out.writeTextures |= bit;
                    why = "shares a writable slot with another resource";
                    break;
                }

                binding.role = PipelineSlotRole::WritableBuffer;
                BufferViewKind kind = BufferViewKind::Typed;
                PixelShaderType type = PixelTypeOf(resource.component);
                uint32 stride = 0;
                if (resource.shape == ShaderResourceShape::StructuredBuffer) {
                    kind = BufferViewKind::Structured;
                    type = PixelShaderType::None;
                    stride = resource.structureStride;
                } else if (resource.shape == ShaderResourceShape::RawBuffer) {
                    kind = BufferViewKind::Raw;
                    type = PixelShaderType::None;
                }

                fits = (out.writeTextures & bit) == 0 &&
                       AddDrawBufferSlot(out.writeSlots, static_cast<uint32>(slot), kind, type,
                                         stride);
                why = "shares a writable slot with another resource";
                break;
            }
            }

            if (fits && out.count == MaxPipelineSlotBindings) {
                fits = false;
                why = "exceeds the pipeline binding count";
            }

            if (!fits) {
                return Reject(error, "%s shader resource %.*s (%s) %s", stageName, NameLength(name),
                              name.Data(), shader::ShaderResourceKindName(resource.kind), why);
            }

            out.bindings[out.count++] = binding;
        }
    }

    return Result<void>::Success();
}

Result<void> CheckPixelWriteTextures(const DeviceCaps& caps, const PipelineSlots& slots,
                                     char (&error)[PipelineSlotErrorBytes]) noexcept {
    if (!slots.pixelWriteTextures) {
        return Result<void>::Success();
    }

    uint32 images = 0;
    for (uint32 index = 0; index < slots.count; ++index) {
        const PipelineSlotBinding& binding = slots.bindings[index];
        images +=
            binding.stage == ShaderStage::Pixel && binding.role == PipelineSlotRole::WritableTexture
                ? 1u
                : 0u;
    }

    if (!caps.features.pixelStores || images > caps.limits.pixel.storageImages) {
        (void)snprintf(error, sizeof(error),
                       "the pixel shader writes %u storage textures but the device %s", images,
                       caps.features.pixelStores ? "allows fewer pixel storage images"
                                                 : "has no pixel shader storage writes");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

Result<uint32> FindTextureSlot(const shader::ShaderBindingLayout& layout,
                               StringView name) noexcept {
    for (const shader::ShaderBindingResource& resource : layout.resources) {
        if (resource.kind == ShaderResourceKind::SampledTexture && IsTextureShape(resource.shape) &&
            resource.name == name) {
            return Result<uint32>::Success(resource.slot);
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

Result<uint32> FindSamplerSlot(const shader::ShaderBindingLayout& layout,
                               StringView name) noexcept {
    for (const shader::ShaderBindingResource& resource : layout.resources) {
        if (resource.kind == ShaderResourceKind::Sampler && resource.name == name) {
            return Result<uint32>::Success(resource.slot);
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

bool TextureShapeAccepts(ShaderResourceShape shape, TextureDimension dimension,
                         uint32 sampleCount) noexcept {
    const bool single = sampleCount == 1;
    switch (shape) {
    case ShaderResourceShape::Texture2D:
        return dimension == TextureDimension::Texture2D && single;
    case ShaderResourceShape::Texture2DMultisample:
        return dimension == TextureDimension::Texture2D && !single;
    case ShaderResourceShape::Texture2DArray:
        return dimension == TextureDimension::Texture2DArray && single;
    case ShaderResourceShape::Texture2DMultisampleArray:
        return dimension == TextureDimension::Texture2DArray && !single;
    case ShaderResourceShape::Texture3D:
        return dimension == TextureDimension::Texture3D && single;
    case ShaderResourceShape::TextureCube:
        return dimension == TextureDimension::TextureCube && single;
    case ShaderResourceShape::TextureCubeArray:
        return dimension == TextureDimension::TextureCubeArray && single;
    default:
        break;
    }

    return false;
}

PixelShaderType PixelShaderTypeOf(ShaderComponentType component) noexcept {
    switch (component) {
    case ShaderComponentType::Float:
        return PixelShaderType::Float;
    case ShaderComponentType::Int:
        return PixelShaderType::Int;
    case ShaderComponentType::Uint:
        return PixelShaderType::Uint;
    case ShaderComponentType::Uint64:
        return PixelShaderType::Uint64;
    case ShaderComponentType::None:
        break;
    }

    return PixelShaderType::None;
}

Result<uint32> FindConstantBufferSlot(const shader::ShaderBindingLayout& layout,
                                      StringView name) noexcept {
    for (const shader::ShaderBindingResource& resource : layout.resources) {
        if (resource.kind == ShaderResourceKind::ConstantBuffer && resource.name == name) {
            return Result<uint32>::Success(resource.slot);
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

Result<void> MatchShaderVertexInputs(const shader::ShaderBindingLayout& vertex,
                                     const VertexLayout& layout,
                                     char (&error)[PipelineSlotErrorBytes]) noexcept {
    for (uint32 location = 0; location < shader::MaxShaderVertexAttributes; ++location) {
        const ShaderComponentType component = shader::ShaderAttributeComponent(vertex, location);
        if (component == ShaderComponentType::None) {
            continue;
        }

        const VertexAttribute* attribute = nullptr;
        for (const VertexAttribute& candidate : layout.attributes) {
            if (candidate.location == location) {
                attribute = &candidate;
            }
        }

        if (attribute == nullptr) {
            return Reject(error,
                          "vertex shader reads location %u which the vertex layout does not "
                          "provide",
                          location);
        }

        const VertexShaderType wanted =
            component == ShaderComponentType::Int
                ? VertexShaderType::Int
                : (component == ShaderComponentType::Uint ? VertexShaderType::Uint
                                                          : VertexShaderType::Float);
        const VertexShaderType fed = VertexFormatShaderType(attribute->format);
        if (fed != wanted) {
            return Reject(error,
                          "vertex input location %u: format %s feeds %s but the shader reads %s",
                          location, VertexFormatName(attribute->format), VertexShaderTypeName(fed),
                          VertexShaderTypeName(wanted));
        }
    }

    return Result<void>::Success();
}

Result<void> FindPipelineShaders(const DeviceShaderTable& table, const PipelineDesc& desc,
                                 shader::ShaderStageLinkRule rule, const DeviceShaderCode*& vertex,
                                 const DeviceShaderCode*& pixel,
                                 char (&error)[PipelineSlotErrorBytes]) noexcept {
    vertex = table.Find(desc.vertexShader);
    pixel = table.Find(desc.pixelShader);
    if (vertex == nullptr || pixel == nullptr) {
        return Reject(error, "pipeline shader handle is null or stale");
    }

    if (vertex->Stage() != ShaderStage::Vertex || pixel->Stage() != ShaderStage::Pixel) {
        return Reject(error, "pipeline shaders must be a vertex and a pixel shader");
    }

    const char* reason = "";
    if (!shader::CheckShaderStageLink(vertex->Layout(), pixel->Layout(), &reason, rule)) {
        return Reject(error, "%s", reason);
    }

    return Result<void>::Success();
}

Result<void> FindComputeShader(const DeviceShaderTable& table, const ComputePipelineDesc& desc,
                               const DeviceShaderCode*& compute,
                               char (&error)[PipelineSlotErrorBytes]) noexcept {
    compute = table.Find(desc.computeShader);
    if (compute == nullptr) {
        return Reject(error, "compute shader handle is null or stale");
    }

    if (compute->Stage() != ShaderStage::Compute) {
        return Reject(error, "compute pipeline shader must be a compute shader");
    }

    return Result<void>::Success();
}

} // namespace rocks::graphics
