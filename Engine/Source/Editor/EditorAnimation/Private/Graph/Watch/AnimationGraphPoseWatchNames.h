#pragma once

#include "AnimationGraphPoseWatchName.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::nodegraph {

struct Graph;

} // namespace rocks::nodegraph

namespace rocks::editor {

class AnimationGraphPoseWatches;
class GraphPinPresenter;
class GraphViewRead;

// 지켜보는 노드들의 이름을 문서에서 읽는다(Docs/Design/AnimationGraph 28.5절). Pose Watch 탭과
// Curves 탭의 콤보가 같은 이름을 쓴다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)names.Read(model->Read().Value(), presenter, assetName, watches);
//   if (const auto* name = names.Find(node)) { Show(name->name.View()); }
class AnimationGraphPoseWatchNames final {
public:
    explicit AnimationGraphPoseWatchNames(Allocator& allocator) noexcept
        : allocator_(allocator), names_(allocator) {
    }

    AnimationGraphPoseWatchNames(const AnimationGraphPoseWatchNames&) = delete;
    AnimationGraphPoseWatchNames& operator=(const AnimationGraphPoseWatchNames&) = delete;

    // watches의 이름을 다시 읽고, 노드가 문서에 있는지를 watches에 적는다. presenter는 캔버스의
    // 것이고 없어도 된다. assetName은 주 그래프의 이름이다. 오류: 할당과 제목 읽기의 오류. 그때
    // 앞의 이름이 남는다.
    Result<void> Read(const GraphViewRead& read, const GraphPinPresenter* presenter,
                      StringView assetName, AnimationGraphPoseWatches& watches) noexcept;
    void Clear() noexcept;

    // 지켜보지 않거나 문서에 없는 노드면 null이다. 다음 Read까지 유효하다.
    const AnimationGraphPoseWatchName* Find(Guid node) const noexcept;

    // 이름이나 그 수가 바뀔 때마다 커진다. 1부터다.
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    Allocator& allocator_;
    Array<AnimationGraphPoseWatchName> names_;
    uint64 revision_ = 1;
};

} // namespace rocks::editor
