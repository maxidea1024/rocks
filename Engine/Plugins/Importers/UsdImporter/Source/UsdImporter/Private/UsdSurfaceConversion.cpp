#include "UsdLayer.h"
#include <MaterialCook/SurfaceMaterialImport.h>
#include <TextureTools/TextureImport.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::mesh_import::usd_reader {

namespace {

const ShaderValue* Find(const Array<ShaderValue>& values, StringView name) noexcept {
    for (const auto& value : values) {
        if (value.name == name) {
            return &value;
        }
    }

    return nullptr;
}

StringView Text(const Array<ShaderValue>& values, StringView name) noexcept {
    const auto* value = Find(values, name);
    return value ? value->text : StringView{};
}

struct Connection {
    const Shader* shader = nullptr;
    StringView channel;
};

Connection Resolve(const BoundMaterial& material, StringView target) noexcept {
    const auto path = material.path.View();
    if (!target.StartsWith(path) || target.ByteCount() <= path.ByteCount() ||
        target.Data()[path.ByteCount()] != '/') {
        return {};
    }

    const auto child =
        target.SliceBytes(path.ByteCount() + 1, target.ByteCount() - path.ByteCount() - 1);
    constexpr StringView outputs = ".outputs:";
    const usize separator = child.Find(outputs);
    if (separator == StringView::NotFound) {
        return {};
    }

    for (const auto& shader : material.shaders) {
        if (child.SliceBytes(0, separator) == shader.name) {
            const usize start = separator + outputs.ByteCount();
            return {&shader, child.SliceBytes(start, child.ByteCount() - start)};
        }
    }

    return {};
}

Result<TextureAddress> Address(StringView name) noexcept {
    using Out = Result<TextureAddress>;
    if (name.IsEmpty() || name == "useMetadata" || name == "repeat") {
        return Out::Success(TextureAddress::Wrap);
    }

    if (name == "clamp") {
        return Out::Success(TextureAddress::Clamp);
    }

    if (name == "mirror") {
        return Out::Success(TextureAddress::Mirror);
    }

    if (name == "black") {
        return Out::Success(TextureAddress::Border);
    }

    return Out::Failure(ErrorCode::Unsupported);
}

struct TextureUse {
    usize image;
    bool srgb;
    TextureAddress x;
    TextureAddress y;
    ObjectHandle output;
};

struct Reader {
    InterchangeMesh& mesh;
    Layer& layer;
    Span<const AssetImportSource> sources;
    Array<StringView> images;
    Array<TextureUse> textures;

    // 그림 원본이 없으면(없어도 되는 외부 파일 — MeshEditor 10.12절 6) 성공이고 null이다.
    Result<ObjectHandle> Texture(const Shader& shader, bool srgb) noexcept {
        using Out = Result<ObjectHandle>;
        const auto file = Text(shader.attributes, "inputs:file");
        usize image = 0;
        while (image < images.Size() && images[image] != file) {
            ++image;
        }

        if (image == images.Size()) {
            return Out::Failure(ErrorCode::NotFound);
        }

        auto x = Address(Text(shader.attributes, "inputs:wrapS"));
        auto y = Address(Text(shader.attributes, "inputs:wrapT"));
        if (!x || !y) {
            return Out::Failure(ErrorCode::Unsupported);
        }

        for (const auto& use : textures) {
            if (use.image == image && use.srgb == srgb && use.x == x.Value() &&
                use.y == y.Value()) {
                return Out::Success(use.output);
            }
        }

        auto& allocator = mesh.source.GetAllocator();
        auto role = TryFormat(allocator, "image:{}", image);
        auto key = TryFormat(allocator, "Texture_{}_{}_{}_{}", image, srgb ? "Color" : "Linear",
                             static_cast<uint32>(x.Value()), static_cast<uint32>(y.Value()));
        if (!key || !role) {
            return Out::Failure(!key ? key.Error() : role.Error());
        }

        for (const auto& source : sources) {
            if (source.role == role.Value().View()) {
                SurfaceTextureSettings settings;
                settings.srgb = srgb;
                settings.compression =
                    srgb ? TextureCompressionSettings::Default : TextureCompressionSettings::Masks;
                settings.addressX = x.Value();
                settings.addressY = y.Value();
                auto output =
                    ImportSurfaceTexture(*mesh.context, key.Value().View(), source, settings);
                if (output) {
                    if (auto added = textures.TryPushBack(
                            {image, srgb, x.Value(), y.Value(), output.Value()});
                        !added) {
                        return Out::Failure(added.Error());
                    }
                }

                return output;
            }
        }

        return Out::Success(ObjectHandle{});
    }

    Result<void> Sample(const BoundMaterial& mat, const Connection& connection,
                        SurfaceMaterialInput& input, bool color) noexcept {
        if (!connection.shader ||
            Text(connection.shader->attributes, "info:id") != "UsdUVTexture") {
            return UnsupportedUsd();
        }

        const auto& attrs = connection.shader->attributes;
        for (const auto& attr : attrs) {
            if (attr.name != "info:id" && attr.name != "inputs:file" &&
                attr.name != "inputs:sourceColorSpace" && attr.name != "inputs:wrapS" &&
                attr.name != "inputs:wrapT" && attr.name != "inputs:scale" &&
                attr.name != "inputs:bias" && attr.name != "inputs:st.connect" &&
                attr.name != "inputs:fallback") {
                return UnsupportedUsd();
            }
        }

        const auto uv = Resolve(mat, Text(attrs, "inputs:st.connect"));
        if (!uv.shader || uv.channel != "result" ||
            Text(uv.shader->attributes, "info:id") != "UsdPrimvarReader_float2") {
            return UnsupportedUsd();
        }

        auto var = Text(uv.shader->attributes, "inputs:varname");
        if (var.IsEmpty()) {
            auto target = Text(uv.shader->attributes, "inputs:varname.connect");
            const auto path = mat.path.View();
            if (!target.StartsWith(path) || target.ByteCount() <= path.ByteCount() ||
                target.Data()[path.ByteCount()] != '.') {
                return UnsupportedUsd();
            }

            var =
                Text(mat.attributes, target.SliceBytes(path.ByteCount() + 1,
                                                       target.ByteCount() - path.ByteCount() - 1));
        }
        while (input.uv < layer.surface.uvs.Size() && layer.surface.uvs[input.uv].name != var) {
            ++input.uv;
        }

        if (input.uv == layer.surface.uvs.Size()) {
            return InvalidUsd();
        }

        const auto space = Text(attrs, "inputs:sourceColorSpace");
        if (space != "raw" && space != "sRGB" && space != "auto" && !space.IsEmpty()) {
            return UnsupportedUsd();
        }

        const bool srgb = space == "sRGB" || (color && (space == "auto" || space.IsEmpty()));
        input.sampler = srgb ? material::SamplerType::Color : material::SamplerType::Masks;
        uint32 first = 0;
        if (input.vector && connection.channel == "rgb") {
            input.channel = "RGB";
        } else if (!input.vector && connection.channel.ByteCount() == 1) {
            constexpr StringView channels[] = {"R", "G", "B", "A"};
            const auto index = StringView("rgba").Find(connection.channel);
            if (index == StringView::NotFound) {
                return UnsupportedUsd();
            }

            first = static_cast<uint32>(index);
            input.channel = channels[first];
        } else {
            return UnsupportedUsd();
        }

        auto output = Texture(*connection.shader, srgb);
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        if (output.Value().IsNull()) {
            // 그림이 없으면 셰이더의 fallback 출력이고, 그것도 없으면 연결하지 않은 입력과 같다.
            const auto* fallback = Find(attrs, "inputs:fallback");
            if (fallback != nullptr && fallback->components != 4) {
                return InvalidUsd();
            }

            if (fallback != nullptr) {
                input.factor = {fallback->numbers[first],
                                fallback->numbers[input.vector ? 1 : first],
                                fallback->numbers[input.vector ? 2 : first]};
            }

            return Result<void>::Success();
        }

        const auto* scale = Find(attrs, "inputs:scale");
        const auto* bias = Find(attrs, "inputs:bias");
        if ((scale && scale->components != 4) || (bias && bias->components != 4)) {
            return InvalidUsd();
        }

        input.factor = scale ? Vec3(scale->numbers[first], scale->numbers[input.vector ? 1 : first],
                                    scale->numbers[input.vector ? 2 : first])
                             : Vec3(1, 1, 1);
        if (bias) {
            input.bias = {bias->numbers[first], bias->numbers[input.vector ? 1 : first],
                          bias->numbers[input.vector ? 2 : first]};
        }

        input.texture = output.Value();
        return Result<void>::Success();
    }

    Result<ObjectHandle> Material(const BoundMaterial& mat, StringView key) noexcept {
        using Out = Result<ObjectHandle>;
        auto surface = Resolve(mat, Text(mat.attributes, "outputs:surface.connect"));
        if (!surface.shader || surface.channel != "surface" ||
            Text(surface.shader->attributes, "info:id") != "UsdPreviewSurface") {
            return Out::Failure(ErrorCode::Unsupported);
        }

        const auto& attrs = surface.shader->attributes;
        material::MaterialTraitsDesc traits;
        traits.twoSided = layer.surface.doubleSided;
        if (auto* clip = Find(attrs, "inputs:opacityThreshold")) {
            if (clip->components != 1) {
                return Out::Failure(ErrorCode::CorruptData);
            }

            traits.opacityMaskClipValue = clip->numbers[0];
            if (clip->numbers[0] > 0) {
                traits.blendMode = BlendMode::Masked;
            }
        }
        auto* opacity = Find(attrs, "inputs:opacity");
        if (traits.blendMode != BlendMode::Masked &&
            (Find(attrs, "inputs:opacity.connect") || (opacity && opacity->numbers[0] < 1))) {
            traits.blendMode = BlendMode::Translucent;
        }
        struct Parameter {
            StringView name;
            StringView pin;
            bool vector;
            Vec3 fallback;
            bool color;
        };
        const Parameter parameters[] = {
            {"inputs:diffuseColor", "BaseColor", true, {.18f, .18f, .18f}, true},
            {"inputs:emissiveColor", "EmissiveColor", true, {}, true},
            {"inputs:metallic", "Metallic", false, {}, false},
            {"inputs:roughness", "Roughness", false, {.5f, 0, 0}, false},
            {"inputs:normal", "Normal", true, {0, 0, 1}, false},
            {"inputs:occlusion", "AmbientOcclusion", false, {1, 0, 0}, false},
            {"inputs:opacity",
             traits.blendMode == BlendMode::Masked ? "OpacityMask" : "Opacity",
             false,
             {1, 0, 0},
             false},
        };
        Array<SurfaceMaterialInput> inputs(mesh.source.GetAllocator());
        usize recognized = 1 + (Find(attrs, "inputs:opacityThreshold") ? 1 : 0);
        for (const auto& param : parameters) {
            SurfaceMaterialInput input{param.pin, param.vector, param.fallback};
            auto connection = TryFormat(mesh.source.GetAllocator(), "{}.connect", param.name);
            if (!connection) {
                return Out::Failure(connection.Error());
            }
            auto* linked = Find(attrs, connection.Value().View());
            auto* value = Find(attrs, param.name);
            if (value) {
                ++recognized;
                if (value->components != (param.vector ? 3u : 1u)) {
                    return Out::Failure(ErrorCode::CorruptData);
                }

                input.factor = {value->numbers[0], value->numbers[1], value->numbers[2]};
            }

            if (linked) {
                ++recognized;
                if (auto read = Sample(mat, Resolve(mat, linked->text), input, param.color);
                    !read) {
                    return Out::Failure(read.Error());
                }
            }

            if (param.name == "inputs:opacity" && traits.blendMode == BlendMode::Opaque) {
                continue;
            }

            if (auto added = inputs.TryPushBack(input); !added) {
                return Out::Failure(added.Error());
            }
        }

        if (recognized != attrs.Size()) {
            return Out::Failure(ErrorCode::Unsupported);
        }

        return ImportSurfaceMaterial(*mesh.context, key, traits, inputs.View());
    }
};

} // namespace

Result<void> CollectImages(const SurfaceLayer& surface, Array<StringView>& images) noexcept {
    for (const auto& mat : surface.materials) {
        for (const auto& shader : mat.shaders) {
            auto file = Text(shader.attributes, "inputs:file");
            if (Text(shader.attributes, "info:id") != "UsdUVTexture" || file.IsEmpty()) {
                continue;
            }

            bool found = false;
            for (auto existing : images) {
                found |= existing == file;
            }

            if (!found) {
                if (auto added = images.TryPushBack(file); !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CreateFaceMaterials(Layer& layer, Span<const AssetImportSource> sources,
                                 InterchangeMesh& mesh) noexcept {
    auto& allocator = mesh.source.GetAllocator();
    Reader reader{mesh, layer, sources, Array<StringView>(allocator), Array<TextureUse>(allocator)};
    if (auto read = CollectImages(layer.surface, reader.images); !read) {
        return read;
    }

    Array<StringView> bindings(allocator);
    if (auto sized = bindings.TryResize(layer.counts.Size()); !sized) {
        return sized;
    }

    for (const auto& subset : layer.surface.subsets) {
        for (const auto face : subset.faces) {
            if (face >= bindings.Size() || !bindings[face].IsEmpty()) {
                return InvalidUsd();
            }
            bindings[face] = subset.material;
        }
    }

    HashMap<usize, uint32> slots(allocator);
    for (const auto& subset : bindings) {
        if (subset.IsEmpty() && layer.surface.requiresPartition) {
            return InvalidUsd();
        }

        const auto path = subset.IsEmpty() ? layer.surface.binding : subset;
        const auto& materials = layer.surface.materials;
        usize index = 0;
        while (index < materials.Size() && materials[index].path.View() != path) {
            ++index;
        }

        if (index == materials.Size() && !path.IsEmpty()) {
            return InvalidUsd();
        }

        uint32 group;
        if (auto* found = slots.Find(index)) {
            group = *found;
        } else {
            auto key = TryFormat(allocator, "Material_{}", index);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }
            ObjectHandle output{};
            if (index < materials.Size() && mesh.context) {
                auto made = reader.Material(materials[index], key.Value().View());
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                output = made.Value();
            }
            StringView name = path.IsEmpty() ? StringView("Default") : materials[index].name;
            for (const auto& used : mesh.slotNames) {
                if (EqualsIgnoringAsciiCase(name, used.View())) {
                    name = key.Value().View();
                    break;
                }
            }

            auto slot = mesh.AddSlot(name, output);
            if (!slot) {
                return Result<void>::Failure(slot.Error());
            }

            group = slot.Value();
            if (auto stored = slots.Insert(index, group); !stored) {
                return Result<void>::Failure(stored.Error());
            }
        }

        if (auto added = layer.surface.groups.TryPushBack(group); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_import::usd_reader
