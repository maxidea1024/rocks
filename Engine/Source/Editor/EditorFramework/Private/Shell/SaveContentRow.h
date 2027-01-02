#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// Save Content 물음의 행 하나다(dirty 에셋 패키지 — Docs/Design/RocksStrata 33.10절 10).
struct SaveContentRow {
    explicit SaveContentRow(Allocator& allocator) noexcept
        : name(allocator), path(allocator), file(allocator), first(allocator) {
    }

    AssetId id{};
    // 에셋 이름과 경로다(색인 경로가 먼저, 색인에 없으면 집합의 첫 저장 경로).
    String name;
    String path;
    // 디스크의 파일 경로다(경로를 만들지 못하면 비운다).
    String file;
    // 종류의 표시 이름과 아이콘이다(종류 등록부가 없거나 모르는 형식이면 비운다).
    Text typeName;
    ui::VectorImageKey icon{};
    ui::ThemeSlot tint = ui::ThemeSlot::Foreground;
    // 이 행보다 먼저 저장해야 하는 dirty 패키지다(EditorPackageSet::PendingSaves — 저장하면 함께
    // 저장된다, Docs/Design/MeshEditor 10.11절 5).
    Array<AssetId> first;
};

} // namespace rocks::editor
