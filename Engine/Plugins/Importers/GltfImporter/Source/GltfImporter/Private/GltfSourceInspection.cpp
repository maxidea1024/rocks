#include "GltfSourceInspection.h"
#include "GltfDocument.h"

#include <Core/Text/StringBuilder.h>
#include <Core/Text/Uri.h>
#include <cgltf.h>

namespace rocks::mesh_import {

namespace {

// 문서 밖 파일이면 `<kind>:<index>` 역할로 더한다.
Result<void> AddExternal(const char* uri, StringView kind, usize index, bool required,
                         AssetImportInspection& out) noexcept {
    if (uri == nullptr || StringView(uri).StartsWith("data:")) {
        return Result<void>::Success();
    }

    const StringView text(uri);
    Allocator& allocator = out.sources.GetAllocator();
    Array<char> decoded(allocator);
    if (auto sized = decoded.TryResize(text.ByteCount()); !sized) {
        return sized;
    }

    // 잘못된 '%' 표기나 UTF-8이 아닌 결과는 적힌 글자 그대로의 파일 이름으로 본다.
    StringView file = text;
    if (auto written = TryPercentDecode(text, decoded.View()); written) {
        const StringView name(decoded.Data(), written.Value());
        file = name.IsValidUtf8() ? name : text;
    }

    auto role = TryFormat(allocator, "{}:{}", kind, index);
    if (!role) {
        return Result<void>::Failure(role.Error());
    }

    return out.AddSource(role.Value().View(), file, required);
}

} // namespace

Result<bool> InspectGltf(const AssetImportSource& source, AssetImportInspection& out) noexcept {
    using Out = Result<bool>;
    GltfDocument document(out.sources.GetAllocator());
    if (auto parsed = document.Parse(source.bytes); !parsed) {
        return Out::Failure(parsed.Error());
    }

    const cgltf_data& data = *document.Data();
    for (usize index = 0; index < data.buffers_count; ++index) {
        if (auto added = AddExternal(data.buffers[index].uri, "buffer", index, true, out); !added) {
            return Out::Failure(added.Error());
        }
    }

    for (usize index = 0; index < data.images_count; ++index) {
        if (auto added = AddExternal(data.images[index].uri, "image", index, false, out); !added) {
            return Out::Failure(added.Error());
        }
    }

    bool skinned = false;
    for (usize index = 0; index < data.nodes_count; ++index) {
        const cgltf_node& node = data.nodes[index];
        skinned |= node.mesh != nullptr && node.skin != nullptr;
    }

    return Out::Success(skinned);
}

} // namespace rocks::mesh_import
