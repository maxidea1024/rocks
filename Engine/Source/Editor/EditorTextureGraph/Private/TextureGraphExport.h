#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TextureGraphTools/TextureGraphProblem.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::texturegraph {

class TextureGraphGpuQueue;
class TextureGraphNodeRegistry;

} // namespace rocks::texturegraph

namespace rocks::editor {

class EditorAssetSession;
class GraphSessionModel;
class TransactionHistory;

// 텍스처 내보내기의 재료다. 부르는 동안 산다.
struct TextureGraphExportArgs {
    EditorAssetSession& session;
    TransactionHistory& history;
    GraphSessionModel& model;
    const texturegraph::TextureGraphNodeRegistry& nodes;
    WorkerScheduler* scheduler = nullptr;
    // 그림을 GPU로 계산한다. null이거나 실패하면 CPU다.
    texturegraph::TextureGraphGpuQueue* gpu = nullptr;
    // 내보낼 TextureGraph 에셋이다. 결과의 폴더와 이름을 정한다.
    AssetId graph{};
};

struct TextureGraphExportResult {
    uint32 created = 0;
    uint32 updated = 0;
    // 그래프의 문제다(실패했을 때).
    texturegraph::TextureGraphProblem problem;
    // 같은 이름의 에셋이 있어 만들 수 없었다(실패했을 때).
    bool nameTaken = false;
};

// 그래프의 모든 출력을 `<그래프 폴더>/<그래프 이름>_<출력 이름>` Texture2D로 내보낸다
// (Docs/Design/TextureGraph.ko.md 7.4절). 없으면 만들어 저장하고, 있으면 그 에셋의 원본만 바꾼다.
// 그래서 머티리얼의 참조가 이어진다. 바꾼 에셋은 저장하지 않은 편집이고 실행 취소 한 번으로
// 되돌린다.
//
// 모든 그림을 먼저 계산하므로 그래프에 문제가 있으면 아무 에셋도 건드리지 않는다.
//
// 사용 예:
//   TextureGraphExportResult result;
//   auto done = ExportTextureGraph(allocator, {.session = session, ...}, result);
//
// 오류: 출력이 없음 NotFound, 그래프의 문제 InvalidArgument(result.problem), 같은 이름의 에셋이
// Texture2D가 아니거나 파일에서 임포트한 텍스처면 AlreadyExists(result.nameTaken), 계산·만들기·편집
// 기록의 오류. 만들다가 실패하면 앞서 만든 에셋은 남는다(result.created).
Result<void> ExportTextureGraph(Allocator& allocator, const TextureGraphExportArgs& args,
                                TextureGraphExportResult& result) noexcept;

} // namespace rocks::editor
