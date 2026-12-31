#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Ignis/BakeExtractOptions.h>
#include <LevelAssetsEditor/LevelStreamingRowSource.h>
#include <Progress/ProgressTypes.h>

namespace rocks::bake_session {

class BakeSessionFolder;

// 후보를 만드는 입력이다(BuildBakeCandidate). 가리키는 것은 만드는 동안 바뀌지 않아야 한다.
struct BakeCandidateDesc {
    BakeCandidateDesc() noexcept;

    BakeExtractOptions extract;
    LevelStreamingRowSource streamingRows = LevelStreamingRowSource::World;
    const BakeSessionFolder* folder = nullptr;
    // 도는 시도의 장면이다. 새 장면이 이것과 같으면 파일을 쓰지 않고 장면을 버린다.
    Optional<ContentHash> running;
    // 남길 폴더의 장면이다: 도는 것과 다시 쓸 수 있는 것.
    Array<ContentHash> kept;
    // 비어 있지 않으면 지금 저장된 자료가 이 판의 worker로 구운 것과 같을지도 본다.
    StringView currentVersion;
    // 새 장면의 미리보기를 만든다(BakeCandidateScene::preview). 아래 둘은 PrepareBakePreview의
    // 인자다.
    bool preparesPreview = false;
    uint64 maximumPreviewBytes = 0;
    CancelToken previewCancel;
    // 추출의 진행을 보일 작업이다. 없으면 보이지 않는다.
    ProgressTaskId progress = NoProgressTask;
};

} // namespace rocks::bake_session
