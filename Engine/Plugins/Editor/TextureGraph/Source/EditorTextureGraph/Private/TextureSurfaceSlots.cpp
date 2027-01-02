#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureSurfaceSlots.h"

#include <Base/InitializerList.h>
#include <Core/Text/String.h>

namespace rocks::editor {

namespace {

using texturegraph::TextureGraphOutput;
using texturegraph::TextureOutputKind;

struct SlotWord {
    StringView word;
    TextureSurfaceSlot slot;
};

// 이름에 들어 있으면 그 자리인 낱말이다. 앞의 것이 먼저다.
constexpr SlotWord SlotWords[] = {{"normal", TextureSurfaceSlot::Normal},
                                  {"rough", TextureSurfaceSlot::Roughness},
                                  {"metal", TextureSurfaceSlot::Metallic},
                                  {"occlusion", TextureSurfaceSlot::AmbientOcclusion},
                                  {"emissi", TextureSurfaceSlot::EmissiveColor},
                                  {"basecolor", TextureSurfaceSlot::BaseColor},
                                  {"albedo", TextureSurfaceSlot::BaseColor},
                                  {"diffuse", TextureSurfaceSlot::BaseColor}};

void Fill(TextureSurfaceSources& sources, TextureSurfaceSlot slot, usize output,
          uint8 channel) noexcept {
    if (!sources[slot].IsSet()) {
        sources[slot] = {output, channel};
    }
}

// 소문자 영문자만 남긴다.
Result<void> Simplify(StringView name, String& out) noexcept {
    out.Clear();
    for (usize at = 0; at < name.ByteCount(); ++at) {
        const char letter = name.Data()[at];
        const char lower =
            letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
        if (lower >= 'a' && lower <= 'z') {
            if (auto added = out.TryAppend(StringView(&lower, 1)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// 세 값을 담은 그림이면 채우고 참이다.
bool FillPacked(TextureSurfaceSources& sources, StringView name, usize output) noexcept {
    if (name.EndsWith("orm") || name.EndsWith("arm") || name == "occlusionroughnessmetallic") {
        Fill(sources, TextureSurfaceSlot::AmbientOcclusion, output, 0);
        Fill(sources, TextureSurfaceSlot::Roughness, output, 1);
        Fill(sources, TextureSurfaceSlot::Metallic, output, 2);
        return true;
    }

    if (name.EndsWith("rma")) {
        Fill(sources, TextureSurfaceSlot::Roughness, output, 0);
        Fill(sources, TextureSurfaceSlot::Metallic, output, 1);
        Fill(sources, TextureSurfaceSlot::AmbientOcclusion, output, 2);
        return true;
    }

    return false;
}

bool IsUsed(const TextureSurfaceSources& sources, usize output) noexcept {
    for (const TextureSurfaceSource& source : sources.slots) {
        if (source.output == output) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<TextureSurfaceSources>
FindTextureSurfaceSources(Allocator& allocator, Span<const TextureGraphOutput> outputs) noexcept {
    using Found = Result<TextureSurfaceSources>;
    TextureSurfaceSources sources;
    String name(allocator);
    for (usize at = 0; at < outputs.Size(); ++at) {
        if (auto simplified = Simplify(outputs[at].name.View(), name); !simplified) {
            return Found::Failure(simplified.Error());
        }

        if (outputs[at].kind == TextureOutputKind::NormalMap) {
            Fill(sources, TextureSurfaceSlot::Normal, at, 0);
            continue;
        }

        if (FillPacked(sources, name.View(), at)) {
            continue;
        }

        if (name.View() == "ao") {
            Fill(sources, TextureSurfaceSlot::AmbientOcclusion, at, 0);
            continue;
        }

        for (const SlotWord& word : SlotWords) {
            if (name.View().Contains(word.word)) {
                Fill(sources, word.slot, at, 0);
                break;
            }
        }
    }

    for (usize at = 0; at < outputs.Size(); ++at) {
        if (!IsUsed(sources, at)) {
            Fill(sources, TextureSurfaceSlot::BaseColor, at, 0);
        }
    }

    return Found::Success(sources);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
