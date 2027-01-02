#pragma once

#include "NameFindResult.h"
#include "NameFindSettings.h"

#include <AnimationTools/AnimationNameEditing.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class MaterialParameterEditor;
class MeshEditorExtensions;
class TransactionHistory;

// 고칠 것이다. 모두 Run이 도는 동안 산다.
struct NameReplaceRequest {
    AnimationNameKind kind = AnimationNameKind::Curve;
    const NameFindSettings& settings;
    // 찾은 결과와 그 가운데 고칠 에셋이다.
    Span<const NameFindResult> results{};
    Span<const AssetId> assets{};
    // 바꾸지 않고 지운다.
    bool remove = false;
};

struct NameReplaceOutcome {
    // 바꾸거나 지운 이름의 수다.
    usize changedNames = 0;
    // 고치지 못한 이름과, 그런 이름이 있는 에셋의 수다. 까닭은 로그에 있다.
    usize failedNames = 0;
    usize failedAssets = 0;
    // 진행 창에서 취소했다. 아무것도 바뀌지 않았다.
    bool cancelled = false;
};

// 찾은 이름을 여러 에셋에서 한 번에 바꾸거나 지운다(Docs/Design/MeshEditor 17.12절 MX9h3 2–5). 닫힌
// 에셋을 진행 창을 띄우고 열고, 모두 계획한 뒤 실행 취소 기록 하나로 고친다. 고친 패키지는 열린 채
// 남고, 고치지 않은 것 가운데 이 호출이 연 것은 닫는다. 소유 스레드 전용이다.
//
// 사용 예:
//   NameReplacer replacer(allocator, {.history = &history, .packages = &packages,
//                                     .parameters = parameterEditor});
//   auto done = replacer.Run({.kind = kind, .settings = settings, .results = results,
//                             .assets = selected});
//   if (done && done.Value().failedNames != 0) { ... 알린다 ... }
class NameReplacer final {
public:
    // 가리키는 것은 Release까지 산다.
    struct Args {
        TransactionHistory* history = nullptr;
        EditorPackageSet* packages = nullptr;
        // null이면 머티리얼의 파라미터는 고치지 못한 것으로 센다.
        MaterialParameterEditor* parameters = nullptr;
        // 메시를 고치기 전에 알릴 확장들이다(Docs/Design/MeshModeling 3.4절 — 없어도 된다).
        MeshEditorExtensions* extensions = nullptr;
    };

    NameReplacer(Allocator& allocator, const Args& args) noexcept
        : allocator_(allocator), args_(args) {
    }

    NameReplacer(const NameReplacer&) = delete;
    NameReplacer& operator=(const NameReplacer&) = delete;

    void Release() noexcept {
        args_ = {};
    }

    // request의 이름을 고친다. 에셋 하나를 열거나 읽지 못한 것은 결과에 세고 나머지를 고친다.
    // 실패하면 이름은 모두 그대로다. 오류: Release 뒤 NotReady, 다른 편집이 열려 있음 Busy, 기록의
    // 오류, 할당 실패.
    Result<NameReplaceOutcome> Run(const NameReplaceRequest& request) noexcept;

private:
    Allocator& allocator_;
    Args args_;
};

} // namespace rocks::editor
