#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::commandlet_host {

// level-mesh-batch의 인수다. 문자열은 명령행을 빌린다.
struct LevelMeshBatchArguments {
    // 레벨과 prefab은 논리 경로나 AssetId다. 둘은 함께 있거나 함께 없다.
    StringView level;
    StringView prefab;
    // 비지 않으면 이 에셋을 쓰는 묶음을 모두 다룬다(level·prefab은 비었다).
    StringView updateOf;
    StringView project;
    StringView wait;
    // 둘을 함께 쓰지 않는다.
    bool isCheck = false;
    bool isForced = false;
    bool isHelp = false;
};

// args를 읽는다. 사용법에 맞지 않으면 거짓이다.
ROCKS_LEVELMESHBATCHINGCOMMANDLETS_API bool
ParseLevelMeshBatchArguments(Span<const StringView> args, LevelMeshBatchArguments& out) noexcept;

} // namespace rocks::commandlet_host
