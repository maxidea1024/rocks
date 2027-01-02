#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>

namespace rocks {

class HlodBuilderTable;
class HlodSourceTable;
struct TargetProfile;

namespace editor {

class EditorAssetSession;

} // namespace editor

// bake-hlod가 셸 말고 쓰는 것이다. 가리키는 것은 명령보다 오래 산다.
struct BakeHlodInputs {
    using ReadProfile = Delegate<Result<void>(editor::EditorAssetSession&, TargetProfile&)>;

    const HlodSourceTable& sources;
    const HlodBuilderTable& builders;
    // 굽는 호스트의 프로필을 읽는다. 까닭은 로그에 남긴다.
    ReadProfile readProfile;
};

} // namespace rocks
