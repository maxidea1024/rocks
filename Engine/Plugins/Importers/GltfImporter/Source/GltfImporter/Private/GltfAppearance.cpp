#include "GltfAppearance.h"
#include <MaterialCook/SurfaceMaterialImport.h>
#include <TextureTools/TextureImport.h>
#include <Core/Encoding/Base64.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::mesh_import::gltf_reader {

namespace {

struct ImageUse {
    const cgltf_texture* texture;
    material::SamplerType sampler;
    ObjectHandle output;
};

TextureAddress Address(cgltf_wrap_mode wrap) noexcept {
    if (wrap == cgltf_wrap_mode_clamp_to_edge) {
        return TextureAddress::Clamp;
    }

    return wrap == cgltf_wrap_mode_mirrored_repeat ? TextureAddress::Mirror : TextureAddress::Wrap;
}

struct AppearanceReader {
    const cgltf_data& data;
    InterchangeMesh& mesh;
    Span<const cgltf_primitive> primitives;
    Span<const AssetImportSource> sources;
    Array<ImageUse> cache;

    Result<AssetImportSource> Image(const cgltf_image& image, Array<uint8>& scratch) noexcept {
        using Out = Result<AssetImportSource>;
        if (image.buffer_view) {
            const auto* bytes = cgltf_buffer_view_data(image.buffer_view);
            if (!bytes || image.uri) {
                return Out::Failure(ErrorCode::CorruptData);
            }

            return Out::Success({{}, {}, {bytes, image.buffer_view->size}});
        }
        StringView uri(image.uri);
        if (uri.StartsWith("data:")) {
            const auto comma = uri.Find(",");
            if (comma == StringView::NotFound || !uri.SliceBytes(0, comma).EndsWith(";base64")) {
                return Out::Failure(ErrorCode::Unsupported);
            }

            const auto payload = uri.SliceBytes(comma + 1, uri.ByteCount() - comma - 1);
            if (auto resized = scratch.TryResize(payload.ByteCount() / 4 * 3); !resized) {
                return Out::Failure(resized.Error());
            }

            auto decoded = TryBase64Decode(payload, scratch.View());
            if (!decoded) {
                return Out::Failure(decoded.Error());
            }

            return Out::Success({{}, {}, {scratch.Data(), decoded.Value()}});
        }

        auto role =
            TryFormat(scratch.GetAllocator(), "image:{}", static_cast<usize>(&image - data.images));
        if (!role) {
            return Out::Failure(role.Error());
        }

        for (const auto& src : sources) {
            if (src.role == role.Value().View()) {
                return Out::Success(src);
            }
        }

        return Out::Failure(ErrorCode::NotFound);
    }

    Result<ObjectHandle> Texture(const cgltf_texture& texture,
                                 material::SamplerType sampler) noexcept {
        using Out = Result<ObjectHandle>;
        for (const auto& use : cache) {
            if (use.texture == &texture && use.sampler == sampler) {
                return Out::Success(use.output);
            }
        }

        if (!texture.image || texture.has_basisu || texture.has_webp) {
            return Out::Failure(ErrorCode::Unsupported);
        }
        auto& allocator = mesh.source.GetAllocator();
        Array<uint8> scratch(allocator);
        auto source = Image(*texture.image, scratch);
        if (!source) {
            return Out::Failure(source.Error());
        }
        SurfaceTextureSettings settings;
        const bool normal = sampler == material::SamplerType::Normal;
        settings.srgb = sampler == material::SamplerType::Color;
        settings.compression = normal          ? TextureCompressionSettings::Normalmap
                               : settings.srgb ? TextureCompressionSettings::Default
                                               : TextureCompressionSettings::Masks;
        if (texture.sampler) {
            settings.addressX = Address(texture.sampler->wrap_s);
            settings.addressY = Address(texture.sampler->wrap_t);
            switch (texture.sampler->min_filter) {
            case cgltf_filter_type_nearest:
            case cgltf_filter_type_nearest_mipmap_nearest:
                settings.filter = TextureFilter::Nearest;
                break;
            case cgltf_filter_type_linear:
            case cgltf_filter_type_linear_mipmap_nearest:
                settings.filter = TextureFilter::Bilinear;
                break;
            default:
                settings.filter = texture.sampler->mag_filter == cgltf_filter_type_nearest
                                      ? TextureFilter::Nearest
                                      : TextureFilter::Trilinear;
                break;
            }
        }

        auto key =
            TryFormat(allocator, "Texture_{}_{}", static_cast<usize>(&texture - data.textures),
                      normal ? "Normal" : (settings.srgb ? "Color" : "Masks"));
        if (!key) {
            return Out::Failure(key.Error());
        }

        auto output =
            ImportSurfaceTexture(*mesh.context, key.Value().View(), source.Value(), settings);
        if (output) {
            if (auto added = cache.TryPushBack({&texture, sampler, output.Value()}); !added) {
                return Out::Failure(added.Error());
            }
        }

        return output;
    }

    Result<ObjectHandle> Material(const cgltf_material& mat, StringView key,
                                  const cgltf_material* original) noexcept {
        using Out = Result<ObjectHandle>;
        if (mat.unlit || mat.has_pbr_specular_glossiness || mat.has_clearcoat ||
            mat.has_transmission || mat.has_volume || mat.has_ior || mat.has_sheen ||
            mat.has_specular || mat.has_iridescence || mat.has_anisotropy ||
            mat.has_diffuse_transmission || mat.has_dispersion) {
            return Out::Failure(ErrorCode::Unsupported);
        }

        const auto& pbr = mat.pbr_metallic_roughness;
        using Sampler = material::SamplerType;
        material::MaterialTraitsDesc traits;
        traits.blendMode = mat.alpha_mode == cgltf_alpha_mode_mask    ? BlendMode::Masked
                           : mat.alpha_mode == cgltf_alpha_mode_blend ? BlendMode::Translucent
                                                                      : BlendMode::Opaque;
        traits.opacityMaskClipValue = mat.alpha_cutoff;
        traits.twoSided = mat.double_sided;
        const auto* base = pbr.base_color_factor;
        const Vec3 emissive(mat.emissive_factor[0], mat.emissive_factor[1], mat.emissive_factor[2]);
        const float strength =
            mat.has_emissive_strength ? mat.emissive_strength.emissive_strength : 1.0f;
        Array<SurfaceMaterialInput> inputs(mesh.source.GetAllocator());
        bool vertexColor = false;
        for (const auto& primitive : primitives) {
            vertexColor |=
                primitive.material == original &&
                cgltf_find_accessor(&primitive, cgltf_attribute_type_color, 0) != nullptr;
        }

        auto input = [&](StringView pin, bool vector, Vec3 factor, const cgltf_texture_view& view,
                         StringView channel, Sampler sampler, Vec3 bias = {}) -> Result<void> {
            SurfaceMaterialInput value{pin, vector, factor, bias};
            value.multiplyVertexColor =
                vertexColor && (pin == "BaseColor" || pin == "Opacity" || pin == "OpacityMask");
            if (view.texture) {
                if (view.has_transform || view.texcoord < 0 ||
                    static_cast<uint32>(view.texcoord) >= MeshMaxTexCoords) {
                    return Result<void>::Failure(ErrorCode::Unsupported);
                }

                for (const auto& primitive : primitives) {
                    if (primitive.material == original &&
                        !cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord,
                                             view.texcoord)) {
                        return Result<void>::Failure(ErrorCode::CorruptData);
                    }
                }

                auto texture = Texture(*view.texture, sampler);
                if (!texture) {
                    return Result<void>::Failure(texture.Error());
                }

                value.texture = texture.Value();
                value.channel = channel;
                value.sampler = sampler;
                value.uv = static_cast<uint32>(view.texcoord);
            }

            return inputs.TryPushBack(value);
        };
        auto result = input("BaseColor", true, {base[0], base[1], base[2]}, pbr.base_color_texture,
                            "RGB", Sampler::Color);
        if (result) {
            result = input("Metallic", false, {pbr.metallic_factor, 0, 0},
                           pbr.metallic_roughness_texture, "B", Sampler::Masks);
        }

        if (result) {
            result = input("Roughness", false, {pbr.roughness_factor, 0, 0},
                           pbr.metallic_roughness_texture, "G", Sampler::Masks);
        }

        if (result) {
            result = input("EmissiveColor", true, emissive * strength, mat.emissive_texture, "RGB",
                           Sampler::Color);
        }

        if (result && mat.normal_texture.texture) {
            const float xy = mat.normal_texture.scale;
            result = input("Normal", true, {xy, xy, 1}, mat.normal_texture, "RGB", Sampler::Normal);
        }

        if (result && mat.occlusion_texture.texture) {
            const float ao = mat.occlusion_texture.scale;
            result = input("AmbientOcclusion", false, {ao, 0, 0}, mat.occlusion_texture, "R",
                           Sampler::Masks, {1 - ao, 0, 0});
        }

        if (result && traits.blendMode != BlendMode::Opaque) {
            result = input(traits.blendMode == BlendMode::Masked ? "OpacityMask" : "Opacity", false,
                           {base[3], 0, 0}, pbr.base_color_texture, "A", Sampler::Color);
        }

        if (!result) {
            return Out::Failure(result.Error());
        }

        SurfaceDeformation deformation = SurfaceDeformation::None;
        for (cgltf_size i = 0; i < mat.extensions_count; ++i) {
            if (StringView(mat.extensions[i].name) == "ROCKS_parallax") {
                if (traits.blendMode != BlendMode::Opaque || !pbr.base_color_texture.texture) {
                    return Out::Failure(ErrorCode::InvalidArgument);
                }

                inputs[0].parallaxRatio = 0.018f;
                continue;
            }

            const bool foliage = StringView(mat.extensions[i].name) == "ROCKS_wind_foliage";
            if (!foliage && StringView(mat.extensions[i].name) != "ROCKS_wind_cloth") {
                continue;
            }

            if (deformation != SurfaceDeformation::None) {
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            for (const auto& primitive : primitives) {
                if (primitive.material == original &&
                    !cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord,
                                         foliage ? 1 : 0)) {
                    return Out::Failure(ErrorCode::InvalidArgument);
                }
            }

            deformation = foliage ? SurfaceDeformation::WindFoliage : SurfaceDeformation::WindCloth;
        }

        return ImportSurfaceMaterial(*mesh.context, key, traits, inputs.View(), deformation);
    }
};

} // namespace

Result<void> ReadAppearance(const cgltf_data& data, Span<const cgltf_primitive> primitives,
                            Span<const AssetImportSource> sources, InterchangeMesh& mesh,
                            Array<uint32>& groups, usize& external) noexcept {
    auto& allocator = mesh.source.GetAllocator();
    AppearanceReader reader{data, mesh, primitives, sources, Array<ImageUse>(allocator)};
    HashMap<usize, uint32> slots(allocator);
    for (const auto& primitive : primitives) {
        const auto* mat = primitive.material;
        const usize index = mat ? static_cast<usize>(mat - data.materials) : data.materials_count;
        uint32 group;
        if (auto* found = slots.Find(index)) {
            group = *found;
        } else {
            auto key = TryFormat(allocator, "Material_{}", index);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }
            ObjectHandle output;
            if (mesh.context) {
                cgltf_material fallback{};
                for (auto& component : fallback.pbr_metallic_roughness.base_color_factor) {
                    component = 1.0f;
                }

                fallback.pbr_metallic_roughness.metallic_factor = 1.0f;
                fallback.pbr_metallic_roughness.roughness_factor = 1.0f;
                auto made = reader.Material(mat ? *mat : fallback, key.Value().View(), mat);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                output = made.Value();
            }
            StringView name = mat ? StringView(mat->name) : StringView("Default");
            for (const auto& used : mesh.slotNames) {
                if (EqualsIgnoringAsciiCase(used.View(), name)) {
                    name = {};
                    break;
                }
            }

            auto slot = mesh.AddSlot(name.IsEmpty() ? key.Value().View() : name, output);
            if (!slot) {
                return Result<void>::Failure(slot.Error());
            }

            group = slot.Value();
            if (auto stored = slots.Insert(index, group); !stored) {
                return Result<void>::Failure(stored.Error());
            }
        }

        if (auto added = groups.TryPushBack(group); !added) {
            return added;
        }
    }

    for (usize i = 0; i < data.images_count; ++i) {
        if (data.images[i].uri && !StringView(data.images[i].uri).StartsWith("data:")) {
            auto role = TryFormat(allocator, "image:{}", i);
            if (!role) {
                return Result<void>::Failure(role.Error());
            }

            for (const auto& source : sources) {
                if (source.role == role.Value().View()) {
                    ++external;
                }
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_import::gltf_reader
