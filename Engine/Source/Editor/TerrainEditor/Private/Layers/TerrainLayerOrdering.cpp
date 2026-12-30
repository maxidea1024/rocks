// Target Layers 목록의 차례와 거르기(Docs/Design/Terrain 8.10.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainLayerEntry.h"
#include "TerrainLayerOrdering.h"

#include <Core/Algorithms.h>
#include <Core/Error.h>
#include <Core/Move.h>

namespace rocks {

namespace {

// 섞기 방식의 차례다. layer info가 없는 것이 맨 뒤다.
int32 LayerBlendRank(const TerrainLayerEntry& entry) noexcept {
    constexpr int32 NoInfoRank = 3;
    if (!entry.hasLayerInfo) {
        return NoInfoRank;
    }

    switch (entry.blendMethod) {
    case TerrainLayerBlendMethod::PremultipliedAlphaBlending:
        return 0;
    case TerrainLayerBlendMethod::FinalWeightBlending:
        return 1;
    case TerrainLayerBlendMethod::None:
        break;
    }

    return NoInfoRank - 1;
}

// left가 right보다 먼저 보이는지다. 모든 것이 같으면 목록에 먼저 더한 것이 먼저다.
bool LayerIsBefore(Span<const TerrainLayerEntry> entries, TerrainTargetLayerOrder order, usize left,
                   usize right) noexcept {
    const TerrainLayerEntry& a = entries[left];
    const TerrainLayerEntry& b = entries[right];
    if (order == TerrainTargetLayerOrder::BlendMethod) {
        const int32 rankA = LayerBlendRank(a);
        const int32 rankB = LayerBlendRank(b);
        if (rankA != rankB) {
            return rankA < rankB;
        }

        // 이름 없는 묶음은 빈 글자라 먼저다.
        const int group = CompareIgnoringAsciiCase(a.blendGroup.View(), b.blendGroup.View());
        if (group != 0) {
            return group < 0;
        }
    }

    const int name = CompareIgnoringAsciiCase(a.name.View(), b.name.View());
    return name != 0 ? name < 0 : left < right;
}

// text의 어느 자리에 word가 있는지다.
bool LayerContainsWord(StringView text, StringView word) noexcept {
    for (usize start = 0; start + word.ByteCount() <= text.ByteCount(); ++start) {
        if (EqualsIgnoringAsciiCase(StringView(text.Data() + start, word.ByteCount()), word)) {
            return true;
        }
    }

    return false;
}

// 이름이 있는 자리다. 없으면 shown의 크기다.
usize LayerIndexOf(Span<const Name> shown, Name layer) noexcept {
    usize index = 0;
    while (index < shown.Size() && shown[index] != layer) {
        ++index;
    }

    return index;
}

} // namespace

Result<void> TerrainLayerOrdering::Sort(Span<const TerrainLayerEntry> entries,
                                        const TerrainTargetLayerOrdering& ordering,
                                        Array<usize>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(entries.Size()); !reserved) {
        return reserved;
    }

    if (ordering.order == TerrainTargetLayerOrder::Custom) {
        for (const Name name : ordering.names) {
            for (usize index = 0; index < entries.Size(); ++index) {
                if (entries[index].layer == name && !out.Contains(index)) {
                    (void)out.TryPushBack(index); // 자리를 확보했다
                }
            }
        }
    }

    // 정한 차례에 없는 layer는 목록에 더한 차례로 뒤에 온다.
    for (usize index = 0; index < entries.Size(); ++index) {
        if (!out.Contains(index)) {
            (void)out.TryPushBack(index);
        }
    }

    if (ordering.order == TerrainTargetLayerOrder::Custom) {
        return Result<void>::Success();
    }

    if (ordering.order != TerrainTargetLayerOrder::Default) {
        algo::Sort(Span<usize>(out.Data(), out.Size()), [&](usize left, usize right) noexcept {
            return LayerIsBefore(entries, ordering.order, left, right);
        });
    }

    if (ordering.isDescending) {
        for (usize index = 0; index < out.Size() / 2; ++index) {
            const usize last = out.Size() - 1 - index;
            const usize kept = out[index];
            out[index] = out[last];
            out[last] = kept;
        }
    }

    return Result<void>::Success();
}

bool TerrainLayerOrdering::Matches(StringView name, StringView text) noexcept {
    usize start = 0;
    while (start < text.ByteCount()) {
        usize end = start;
        while (end < text.ByteCount() && text.Data()[end] != ' ' && text.Data()[end] != '\t') {
            ++end;
        }

        if (!LayerContainsWord(name, StringView(text.Data() + start, end - start))) {
            return false;
        }

        start = end + 1;
    }

    return true;
}

Result<void> TerrainLayerOrdering::Move(Span<const Name> shown, Name layer, Name target,
                                        Array<Name>& out) noexcept {
    const usize from = LayerIndexOf(shown, layer);
    const usize to = LayerIndexOf(shown, target);
    if (from == shown.Size() || to == shown.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    out.Clear();
    if (auto copied = out.TryAppend(shown); !copied) {
        return copied;
    }

    // 뺀 뒤의 to 자리에 넣는다.
    for (usize index = from; index < to; ++index) {
        out[index] = out[index + 1];
    }

    for (usize index = from; index > to; --index) {
        out[index] = out[index - 1];
    }

    out[to] = layer;
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
