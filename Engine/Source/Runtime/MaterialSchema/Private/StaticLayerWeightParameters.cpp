#include <ContentHashing/ContentHasher.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>

// 노드 없이 만들어지는 layer weight 파라미터의 이름과 키다(Docs/Design/Terrain 14.6.2절).
namespace rocks::material {

namespace {

constexpr StringView WeightmapPrefix = "Weightmap";
constexpr StringView LayerMaskPrefix = "LayerMask_";
constexpr usize GuidHalfBytes = sizeof(uint64);
constexpr uint32 BitsPerByte = 8;

// 해시 byte 여덟 개를 첫 byte가 가장 높은 자리인 수로 읽는다(기계의 byte 순서와 무관하다).
uint64 ReadHashHalf(const ContentHash& hash, usize first) noexcept {
    uint64 value = 0;
    for (usize index = 0; index < GuidHalfBytes; ++index) {
        value = (value << BitsPerByte) | static_cast<uint64>(hash.bytes[first + index]);
    }

    return value;
}

} // namespace

Result<void> FoldLayerName(StringView layerName, String& out) noexcept {
    SystemAllocator scratch;
    StringBuilder<> text(scratch);
    // UTF-8 글자를 byte로 자르지 않도록 대문자 사이를 통째로 붙인다.
    usize kept = 0;
    for (usize index = 0; index < layerName.ByteCount(); ++index) {
        const char character = layerName.Data()[index];
        if (character < 'A' || character > 'Z') {
            continue;
        }

        text << layerName.SliceBytes(kept, index - kept);
        if (auto added = text.TryAppendAscii(static_cast<char>(character - 'A' + 'a')); !added) {
            return added;
        }

        kept = index + 1;
    }

    text << layerName.SliceBytes(kept, layerName.ByteCount() - kept);
    if (auto status = text.Status(); !status) {
        return status;
    }

    return out.TryAssign(text.View());
}

Result<void> MakeWeightmapParameterName(uint32 weightmapIndex, String& out) noexcept {
    SystemAllocator scratch;
    StringBuilder<> text(scratch);
    text << WeightmapPrefix << weightmapIndex;
    if (auto status = text.Status(); !status) {
        return status;
    }

    return out.TryAssign(text.View());
}

Result<void> MakeLayerMaskParameterName(StringView layerName, String& out) noexcept {
    if (layerName.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SystemAllocator scratch;
    String folded(scratch);
    if (auto done = FoldLayerName(layerName, folded); !done) {
        return done;
    }

    if (auto assigned = out.TryAssign(LayerMaskPrefix); !assigned) {
        return assigned;
    }

    return out.TryAppend(folded.View());
}

Guid GeneratedParameterId(StringView parameterName) noexcept {
    const ContentHash hash = ContentHasher::Hash(Span<const uint8>(
        reinterpret_cast<const uint8*>(parameterName.Data()), parameterName.ByteCount()));
    return Guid{ReadHashHalf(hash, 0), ReadHashHalf(hash, GuidHalfBytes)};
}

bool IsGeneratedStaticSwitch(Guid parameterId) noexcept {
    return parameterId == GeneratedParameterId(WeightmapUvScaleBiasParameterName);
}

void MakeGeneratedParameterKey(StringView parameterName, ParameterKey& out) noexcept {
    out.ownerAssetId = GeneratedMaterialParameterOwner;
    out.parameterId = GeneratedParameterId(parameterName);
    out.scope.kind = ParameterScopeKind::Global;
    out.scope.layer = Guid{};
    out.scope.callPath.Clear();
}

} // namespace rocks::material
