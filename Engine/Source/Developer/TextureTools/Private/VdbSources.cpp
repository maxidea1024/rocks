#include "VdbSources.h"

#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

// VDB 소스 이름과 속성 배정이다(Docs/Design/Renderer 48.11절 5 — UE FindOpenVDBImportDefaults
// 대응).
namespace rocks::vdb_import {

namespace {

constexpr StringView DensitySourceName = "density";
constexpr StringView ComponentSuffixes[ComponentSlots] = {".X", ".Y", ".Z", ".W"};
constexpr usize NameBuilderBytes = 128;

// 채운 마지막 칸까지의 성분 수에 맞는 형식이다(3은 4로 올린다). 채운 칸이 없으면 Unknown이다.
graphics::PixelFormat AttributeFormat(const Assignment& assignment, usize attribute,
                                      SparseVolumeImportFormat format) noexcept {
    using graphics::PixelFormat;
    constexpr PixelFormat Formats[3][3] = {
        {PixelFormat::R8Unorm, PixelFormat::RG8Unorm, PixelFormat::RGBA8Unorm},
        {PixelFormat::R16Float, PixelFormat::RG16Float, PixelFormat::RGBA16Float},
        {PixelFormat::R32Float, PixelFormat::RG32Float, PixelFormat::RGBA32Float}};
    usize count = 0;
    for (usize component = 0; component < ComponentSlots; ++component) {
        if (assignment.slots[attribute * ComponentSlots + component] != NoSource) {
            count = component + 1;
        }
    }

    if (count == 0) {
        return PixelFormat::Unknown;
    }

    usize row = 1;
    if (format == SparseVolumeImportFormat::Unorm8) {
        row = 0;
    } else if (format == SparseVolumeImportFormat::Float32) {
        row = 2;
    }

    return Formats[row][count > 2 ? 2 : count - 1];
}

Assignment AssignAutomatically(Span<const Source> sources) noexcept {
    Assignment out;
    usize density = NoSource;
    for (usize index = 0; index < sources.Size() && density == NoSource; ++index) {
        density = EqualsIgnoringAsciiCase(sources[index].name.View(), DensitySourceName) ? index
                                                                                         : NoSource;
    }

    // 나머지가 셋이면 네 성분 형식의 한 칸을 버리게 되므로 UE처럼 앞에서부터 채운다.
    const usize others = sources.Size() - (density != NoSource ? 1 : 0);
    if (density != NoSource && others <= ComponentSlots && others != 3) {
        out.slots[0] = density;
        usize slot = ComponentSlots;
        for (usize index = 0; index < sources.Size(); ++index) {
            if (index != density) {
                out.slots[slot++] = index;
            }
        }

        out.formats[0] = AttributeFormat(out, 0, SparseVolumeImportFormat::Unorm8);
        out.formats[1] = AttributeFormat(out, 1, SparseVolumeImportFormat::Float16);
        return out;
    }

    for (usize index = 0; index < sources.Size() && index < SlotCount; ++index) {
        out.slots[index] = index;
    }

    out.ignored = sources.Size() > SlotCount ? sources.Size() - SlotCount : 0;
    out.formats[0] = AttributeFormat(out, 0, SparseVolumeImportFormat::Float16);
    out.formats[1] = AttributeFormat(out, 1, SparseVolumeImportFormat::Float16);
    return out;
}

} // namespace

Result<void> ListSources(const VdbFile& file, Array<Source>& out) noexcept {
    out.Clear();
    usize count = 0;
    for (const VdbGridInfo& info : file.Grids()) {
        count += info.supported ? info.componentCount : 0;
    }

    // 이름은 out의 원소가 가지므로 미리 자리를 잡아 아래 표의 키가 옮겨지지 않게 한다.
    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    // 이름 → 겹칠 때 다음에 붙여 볼 번호다.
    HashMap<StringView, uint32> used(out.GetAllocator());
    if (auto reserved = used.Reserve(count); !reserved) {
        return reserved;
    }

    for (usize grid = 0; grid < file.Grids().Size(); ++grid) {
        const VdbGridInfo& info = file.Grids()[grid];
        const uint32 components = info.supported ? info.componentCount : 0;
        const bool named = !info.name.IsEmpty() && info.name.IsValidUtf8();
        for (uint32 component = 0; component < components; ++component) {
            StringBuilder<NameBuilderBytes> base(out.GetAllocator());
            auto built = named ? base.TryAppend(info.name) : base.TryAppendFormat("[{}]", grid);
            if (built && components > 1) {
                built = base.TryAppend(ComponentSuffixes[component]);
            }

            if (!built) {
                return built;
            }

            StringBuilder<NameBuilderBytes> name(out.GetAllocator());
            if (auto copied = name.TryAppend(base.View()); !copied) {
                return copied;
            }

            uint32* next = used.Find(base.View());
            while (used.Find(name.View()) != nullptr) {
                name.Clear();
                if (auto numbered = name.TryAppendFormat("{}[{}]", base.View(), (*next)++);
                    !numbered) {
                    return numbered;
                }
            }

            auto added = out.TryEmplaceBack(out.GetAllocator());
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            Source& source = *added.Value();
            source.grid = grid;
            source.component = component;
            if (auto assigned = source.name.TryAssign(name.View()); !assigned) {
                return assigned;
            }

            if (auto inserted = used.Insert(source.name.View(), 1u); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }
    }

    return Result<void>::Success();
}

usize FindSource(Span<const Source> sources, StringView name) noexcept {
    for (usize index = 0; index < sources.Size(); ++index) {
        if (sources[index].name.View() == name) {
            return index;
        }
    }

    return NoSource;
}

Result<Assignment> AssignSources(Span<const Source> sources,
                                 const SparseVolumeTextureImportOptions* options,
                                 usize& missing) noexcept {
    missing = NoSource;
    if (options == nullptr) {
        return Result<Assignment>::Success(AssignAutomatically(sources));
    }

    const StringView names[SlotCount] = {
        options->attributesA.x.View(), options->attributesA.y.View(), options->attributesA.z.View(),
        options->attributesA.w.View(), options->attributesB.x.View(), options->attributesB.y.View(),
        options->attributesB.z.View(), options->attributesB.w.View()};
    Assignment out;
    bool any = false;
    for (usize slot = 0; slot < SlotCount; ++slot) {
        if (names[slot].IsEmpty()) {
            continue;
        }

        any = true;
        out.slots[slot] = FindSource(sources, names[slot]);
        if (out.slots[slot] == NoSource) {
            missing = slot;
            return Result<Assignment>::Failure(ErrorCode::NotFound);
        }
    }

    if (!any) {
        return Result<Assignment>::Success(AssignAutomatically(sources));
    }

    out.formats[0] = AttributeFormat(out, 0, options->attributesA.format);
    out.formats[1] = AttributeFormat(out, 1, options->attributesB.format);
    return Result<Assignment>::Success(out);
}

} // namespace rocks::vdb_import
