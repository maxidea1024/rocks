#pragma once

#include <Base/Compiler.h>
#include <AssetRuntime/Package.h>
#include <Meta/Annotations.h>

namespace rocks::asset_fixture {

// 편집 명령으로 고칠 수 있는 에셋이다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.10절
// ST4e2a — 에셋 문서 편집·저장·undo 시험). level은 Edit 필드다(명령이 쓴다).
ROCKS_CLASS()
struct EditableAsset final : Asset {
    ROCKS_GENERATED_BODY()

    explicit EditableAsset(Allocator& allocator) noexcept {
        (void)allocator;
    }

    ROCKS_PROPERTY(Edit) int32 level = 0;
};

} // namespace rocks::asset_fixture
