#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::commandlet_host {

// asset-import-lod의 인수다. 문자열은 명령행을 빌린다.
struct MeshLodImportArguments {
    // 논리 경로나 AssetId다.
    StringView mesh;
    uint32 lod = 0;
    StringView source;
    StringView project;
    StringView wait;
    bool isHelp = false;
};

// args를 읽는다. 사용법에 맞지 않으면 거짓이다(lod는 1 이상, StaticMeshMaxLods 미만의 십진수).
bool ParseMeshLodImportArguments(Span<const StringView> args, MeshLodImportArguments& out) noexcept;

} // namespace rocks::commandlet_host
