#include "UsdSourceInspection.h"
#include "UsdLayer.h"

#include <Core/Text/StringBuilder.h>

namespace rocks::mesh_import {

Result<bool> InspectUsd(const AssetImportSource& source, AssetImportInspection& out) noexcept {
    using Out = Result<bool>;
    using namespace usd_reader;
    Allocator& allocator = out.sources.GetAllocator();
    Layer layer(allocator);
    // 스킨 문법까지 받아 읽는다. 스킨인지는 읽은 뒤에야 안다.
    if (auto read = ReadLayer(source.bytes, layer, true); !read) {
        return Out::Failure(read.Error());
    }

    Array<StringView> images(allocator);
    if (auto collected = CollectImages(layer.surface, images); !collected) {
        return Out::Failure(collected.Error());
    }

    for (usize index = 0; index < images.Size(); ++index) {
        auto role = TryFormat(allocator, "image:{}", index);
        if (!role) {
            return Out::Failure(role.Error());
        }

        if (auto added = out.AddSource(role.Value().View(), images[index], false); !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(!layer.skeletonPath.View().IsEmpty() || !layer.binding.IsEmpty());
}

} // namespace rocks::mesh_import
