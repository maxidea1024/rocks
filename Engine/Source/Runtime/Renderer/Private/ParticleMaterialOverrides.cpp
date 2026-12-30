#include <Renderer/ParticleMaterialOverrides.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace {

bool IsNumericParameter(material::MaterialParameterType type) noexcept {
    return type == material::MaterialParameterType::Scalar ||
           type == material::MaterialParameterType::Vector ||
           type == material::MaterialParameterType::DoubleVector ||
           type == material::MaterialParameterType::DynamicBool;
}

bool SameEntries(Span<const RenderParticleMaterialOverride> left,
                 Span<const RenderParticleMaterialOverride> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

ParticleMaterialOverrides::ParticleMaterialOverrides(Allocator& allocator) noexcept
    : sets_(allocator), constants_(allocator), textures_(allocator), values_(allocator) {
}

void ParticleMaterialOverrides::Clear() noexcept {
    sets_.Clear();
    constants_.Clear();
    textures_.Clear();
    lastEntries_ = {};
    lastMaterial_ = {};
    lastSet_ = NoParticleMaterialSet;
}

const char* ParticleMaterialOverrides::EntryViolation(const RenderParticleMaterialOverride& entry,
                                                      const RenderMaterial& material) noexcept {
    if (entry.parameter >= material.parameters.Size()) {
        return "the parameter number is outside the material";
    }

    const material::MaterialParameterType type = material.parameters[entry.parameter].type;
    if (type == material::MaterialParameterType::Texture) {
        return entry.texture.IsNull() ? "the texture is null" : nullptr;
    }

    if (!IsNumericParameter(type)) {
        return "the parameter type cannot change for one batch";
    }

    const Vec4& value = entry.value;
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z) &&
                   math::IsFinite(value.w)
               ? nullptr
               : "the value is not finite";
}

Result<uint32> ParticleMaterialOverrides::Add(RenderMaterialId material,
                                              Span<const RenderParticleMaterialOverride> entries,
                                              RenderMaterialTable& materials) noexcept {
    if (entries.IsEmpty()) {
        return Result<uint32>::Success(NoParticleMaterialSet);
    }

    if (lastMaterial_ == material && SameEntries(lastEntries_, entries)) {
        return Result<uint32>::Success(lastSet_);
    }

    const RenderMaterial* source = materials.Find(material);
    if (source == nullptr) {
        return Result<uint32>::Failure(ErrorCode::StaleHandle);
    }

    if (auto sized = values_.TryResize(source->parameters.Size()); !sized) {
        return Result<uint32>::Failure(sized.Error());
    }

    for (usize index = 0; index < values_.Size(); ++index) {
        const double* defaults = source->parameters[index].defaults;
        values_[index] = Vec4d(defaults[0], defaults[1], defaults[2], defaults[3]);
    }

    const usize firstTexture = textures_.Size();
    const usize firstConstant = constants_.Size();
    const auto fail = [this, firstTexture, firstConstant](ErrorCode error) noexcept {
        (void)textures_.TryResize(firstTexture);
        (void)constants_.TryResize(firstConstant);
        return Result<uint32>::Failure(error);
    };
    bool used = false;
    for (const RenderParticleMaterialOverride& entry : entries) {
        if (const char* reason = EntryViolation(entry, *source); reason != nullptr) {
            ++ignoredEntries_;
            // 효과가 매 프레임 같은 목록을 보내므로 첫 위반만 알린다.
            if (ignoredEntries_ == 1) {
                Log::Error(LogRenderer,
                           "Render particle material override {Parameter} of material "
                           "{Material}:{MaterialGeneration} is ignored: {Reason} (reported once)",
                           entry.parameter, material.slot.index, material.slot.generation, reason);
            }

            continue;
        }

        used = true;
        if (source->parameters[entry.parameter].type != material::MaterialParameterType::Texture) {
            const Vec4& value = entry.value;
            values_[entry.parameter] =
                Vec4d(static_cast<double>(value.x), static_cast<double>(value.y),
                      static_cast<double>(value.z), static_cast<double>(value.w));
            continue;
        }

        const RenderMaterialTextureOverride texture{entry.parameter, entry.texture,
                                                    entry.textureExtent};
        bool replaced = false;
        for (usize index = firstTexture; index < textures_.Size(); ++index) {
            if (textures_[index].parameter == entry.parameter) {
                textures_[index] = texture;
                replaced = true;
            }
        }

        if (!replaced) {
            if (auto pushed = textures_.TryPushBack(texture); !pushed) {
                return fail(pushed.Error());
            }
        }
    }

    uint32 result = NoParticleMaterialSet;
    if (used) {
        ParticleMaterialSet set;
        set.material = material;
        set.firstConstant = static_cast<uint32>(firstConstant);
        set.firstTexture = static_cast<uint32>(firstTexture);
        set.textureCount = static_cast<uint32>(textures_.Size() - firstTexture);
        if (auto evaluated = materials.EvaluateConstants(
                material, values_.View(), constants_,
                textures_.View().Slice(firstTexture, textures_.Size() - firstTexture));
            !evaluated) {
            return fail(evaluated.Error());
        }

        set.constantCount = static_cast<uint32>(constants_.Size() - firstConstant);
        result = static_cast<uint32>(sets_.Size());
        if (auto pushed = sets_.TryPushBack(set); !pushed) {
            return fail(pushed.Error());
        }
    }

    lastEntries_ = entries;
    lastMaterial_ = material;
    lastSet_ = result;
    return Result<uint32>::Success(result);
}

} // namespace rocks::render
