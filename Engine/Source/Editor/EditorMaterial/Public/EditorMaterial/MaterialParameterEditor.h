#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 스칼라 파라미터 하나의 새 이름이다. from은 대소문자만 다른 이름도 가리킨다: 머티리얼에서는 한
// 파라미터다. to가 None이면 그 파라미터의 노드를 모두 지운다.
struct MaterialParameterChange {
    Name from{};
    Name to{};
};

// 열려 있는 머티리얼의 스칼라 파라미터를 화면 없이 고친다(Docs/Design/MeshEditor 17.12절 MX9h3 5).
// 대상은 ScalarParameter와 CurveAtlasRowParameter 노드다. 머티리얼 편집기 창이 열려 있으면 같은
// 그래프 세션을 쓰므로 화면이 바로 따라 바뀐다. EditorMaterialModuleApi로 얻는다. 소유 스레드
// 전용이다.
//
// 사용 예:
//   if (auto opened = parameters.Open(material); !opened) { return opened; }
//   auto begun = history.Begin("Replace Curves");
//   const MaterialParameterChange changes[] = {{.from = smile, .to = grin}};
//   auto done = parameters.Change(material, changes, "Replace Curves");
//   // 실패하면 CancelFailedEdit, 아니면 history.End
class MaterialParameterEditor {
public:
    // 열린 패키지 material의 그래프를 고칠 준비를 한다. 이미 준비했으면 그대로다. 문서와 세션은
    // 열린 채 남아 나중에 여는 편집기 창이 이어 쓴다. 오류: 셸에 에셋 편집이 없음 NotReady, 열리지
    // 않은 패키지 NotFound, 머티리얼이 아님 TypeMismatch, 다른 편집이 열려 있음 Busy, 문서나
    // 세션을 여는 오류.
    virtual Result<void> Open(AssetId material) noexcept = 0;

    // 열린 실행 취소 기록 안에서 파라미터의 이름을 바꾸거나 노드를 지운다. 새 이름이 다른
    // 파라미터와 겹치는지는 보지 않는다. 맞는 노드가 없으면 아무것도 하지 않는다. 실패하면 부른
    // 쪽이 그 기록을 취소한다. 오류: 열린 기록이 없음 InvalidArgument, Open 전 NotFound, 읽기 전용
    // PermissionDenied, 노드를 읽거나 쓰는 오류, 그래프 명령의 오류.
    virtual Result<void> Change(AssetId material, Span<const MaterialParameterChange> changes,
                                StringView title) noexcept = 0;

protected:
    ~MaterialParameterEditor() = default;
};

} // namespace rocks::editor
