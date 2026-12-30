#include "TerrainDecodedCombination.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>

namespace rocks {

namespace {

constexpr uint32 CombinationDecimalBase = 10;
constexpr uint32 CombinationHexBase = 16;
constexpr usize EscapeDigits = 2;

// 정규형은 대문자 16진수뿐이다. 아니면 CombinationHexBase를 돌려준다.
uint32 CombinationHexValue(char character) noexcept {
    if (character >= '0' && character <= '9') {
        return static_cast<uint32>(character - '0');
    }

    return character >= 'A' && character <= 'F'
               ? static_cast<uint32>(character - 'A') + CombinationDecimalBase
               : CombinationHexBase;
}

Result<void> ReadCombinationName(Allocator& allocator, StringView escaped, String& out) noexcept {
    StringBuilder<> text(allocator);
    // UTF-8 글자를 byte로 자르지 않도록 escape 사이를 통째로 붙인다.
    usize kept = 0;
    for (usize at = 0; at < escaped.ByteCount(); ++at) {
        if (escaped.Data()[at] != '%') {
            continue;
        }

        text << escaped.SliceBytes(kept, at - kept);
        if (escaped.ByteCount() - at <= EscapeDigits) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const uint32 high = CombinationHexValue(escaped.Data()[at + 1]);
        const uint32 low = CombinationHexValue(escaped.Data()[at + 2]);
        if (high == CombinationHexBase || low == CombinationHexBase) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 정규형은 ASCII 글자만 바꿔 적는다. 아니면 여기서 거부된다.
        const char decoded = static_cast<char>(high * CombinationHexBase + low);
        if (auto added = text.TryAppendAscii(decoded); !added) {
            return added;
        }

        at += EscapeDigits;
        kept = at + 1;
    }

    text << escaped.SliceBytes(kept, escaped.ByteCount() - kept);

    if (auto status = text.Status(); !status) {
        return status;
    }

    return out.TryAssign(text.View());
}

} // namespace

Result<void> TerrainDecodedCombination::Read(Allocator& allocator, StringView value) noexcept {
    const usize count = value.ByteCount();
    usize first = 0;
    for (const TerrainCombinationKind marked :
         {TerrainCombinationKind::HeightmapHoles, TerrainCombinationKind::Polyte}) {
        const StringView marker = TerrainCombinationMarker(marked);
        const usize markerBytes = marker.ByteCount();
        if (count >= markerBytes && value.SliceBytes(0, markerBytes) == marker &&
            (count == markerBytes || value.Data()[markerBytes] == ',')) {
            kind = marked;
            first = markerBytes + 1;
        }
    }

    for (usize begin = first; begin < count;) {
        // 넘친 번호는 다시 쓴 글과 달라져 아래에서 거부된다.
        uint32 weightmap = 0;
        usize at = begin;
        for (; at < count && value.Data()[at] >= '0' && value.Data()[at] <= '9'; ++at) {
            weightmap =
                weightmap * CombinationDecimalBase + static_cast<uint32>(value.Data()[at] - '0');
        }

        if (at == count || value.Data()[at] != ':') {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const usize nameBegin = at + 1;
        usize end = nameBegin;
        while (end < count && value.Data()[end] != ',') {
            ++end;
        }

        String name(allocator);
        if (auto read =
                ReadCombinationName(allocator, value.SliceBytes(nameBegin, end - nameBegin), name);
            !read) {
            return read;
        }

        if (auto pushed = names.TryPushBack(Move(name)); !pushed) {
            return pushed;
        }

        if (auto pushed = weightmapIndices.TryPushBack(weightmap); !pushed) {
            return pushed;
        }

        begin = end + 1;
    }

    Array<TerrainCombinationLayer> layers(allocator);
    if (auto reserved = layers.TryReserve(names.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < names.Size(); ++index) {
        (void)layers.TryPushBack(
            TerrainCombinationLayer{names[index].View(), weightmapIndices[index]});
    }

    String canonical(allocator);
    if (auto made = EncodeTerrainMaterialCombination(allocator, layers.View(), kind, canonical);
        !made) {
        return made;
    }

    return canonical.View() == value ? Result<void>::Success()
                                     : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
