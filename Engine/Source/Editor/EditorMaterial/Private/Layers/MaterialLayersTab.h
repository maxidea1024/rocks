#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Instances/MaterialInstanceDetails.h"
#include "../Instances/MaterialInstanceEditing.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorFramework/Shell/AppliedAssetReader.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class MaterialCookCatalog;
struct MaterialLayerStackView;

} // namespace rocks

namespace rocks::ui {

class Frame;

} // namespace rocks::ui

namespace rocks::editor {

class GraphSessionModel;
class MaterialTemporaryAsset;

// 머티리얼 창의 Layer Parameters 탭의 재료다. details는 셸이 창에 준 Inspector 재료이고 그 문서와
// 명령은 머티리얼의 것이다. 모두 Stop까지 산다.
struct MaterialLayersTabArgs {
    AssetDetailsArgs details{};
    AssetDetailsFactory makeDetails{};
    EditorPackageSet* packages = nullptr;
    const MaterialCookCatalog* catalog = nullptr;
    // 머티리얼 객체와 그 에셋이다.
    ObjectHandle material{};
    AssetId asset{};
    SharedPtr<GraphSessionModel> model{};
    // 다른 창이 적용하지 않은 함수를 적용한 판으로 읽는다(없으면 열린 판).
    AppliedAssetReader* applied = nullptr;
    // 에셋의 경로를 준다(파라미터 툴팁의 "Found in" — 비면 id를 보인다).
    Delegate<Result<void>(AssetId, String&)> readPath{};
    // 쓰지 못한 편집을 알린다(비면 로그만).
    MaterialInstanceEditing::RejectedHandler rejected{};
};

// 머티리얼의 레이어 노드가 처음 갖는 레이어를 고치는 탭이다(Docs/Design/MaterialEditor 15.8절
// "머티리얼 창" — UE SMaterialLayersFunctionsMaterialTree). 고치는 머티리얼을 부모로 한 임시
// 인스턴스를 인스턴스 창의 레이어 화면으로 보이고, 고친 스택은 그래프의 노드에 쓴다(undo 하나).
// 레이어의 파라미터는 함수의 기본값이고 고칠 수 없다.
//
// 임시 인스턴스와 화면은 처음 보일 때 만든다. 만들지 못하면 Error 로그를 남기고 빈 탭으로 둔다.
//
// 수명: 내용은 탭 생성기가 쥐어 이 객체보다 오래 살 수 있다. 소유 스레드 전용이다.
//
// 사용 예:
//   if (auto started = tab.Start(Move(args)); !started) { return started; }
//   ... 프레임마다 tab.Update(canReadGraph, isTabShown);
//   tab.Stop();   // 모델과 문서와 머티리얼을 놓기 전에
class MaterialLayersTab final {
public:
    explicit MaterialLayersTab(Allocator& allocator) noexcept;
    ~MaterialLayersTab() noexcept;

    MaterialLayersTab(const MaterialLayersTab&) = delete;
    MaterialLayersTab& operator=(const MaterialLayersTab&) = delete;

    // 빈 내용을 만든다. 오류: 두 번째 호출이나 재료가 모자람 InvalidArgument, 할당 실패.
    Result<void> Start(MaterialLayersTabArgs&& args) noexcept;

    // 문서와 모델에서 손을 떼고 임시 인스턴스를 버린다(여러 번 불러도 된다).
    void Stop() noexcept;

    // 탭의 내용이다(시작하지 않았으면 null).
    const SharedPtr<ui::Frame>& Panel() const noexcept {
        return panel_;
    }

    // 프레임마다 부른다. 그래프를 읽어도 되고(canRead) 탭이 보이면 바뀐 레이어를 다시 읽는다.
    void Update(bool canRead, bool isShown) noexcept;

    // 다음 Update가 할 일이 있는지다.
    bool NeedsFrames(bool canRead, bool isShown) const noexcept;

    // 레이어 편집이다(처음 보이기 전이면 null — 시험·self-test).
    MaterialInstanceEditing* Editing() const noexcept {
        return editing_.Get();
    }

private:
    // 고치는 머티리얼은 적용하지 않은 판으로 읽는다.
    class Reader final : public AppliedAssetReader {
    public:
        explicit Reader(const MaterialLayersTab& owner) noexcept : owner_(owner) {
        }

        Result<ObjectHandle> OpenApplied(AssetId asset) noexcept override;
        EditorPackageStamp StampApplied(AssetId asset) const noexcept override;

    private:
        const MaterialLayersTab& owner_;
    };

    Result<void> Open() noexcept;
    Result<void> MakeInstance() noexcept;
    Result<void> MakeContent() noexcept;
    void Close() noexcept;
    // 레이어 노드의 레이어를 stack으로 바꾼다.
    Result<void> WriteLayers(StringView title, const MaterialLayerStackView& stack) noexcept;

    Allocator& allocator_;
    MaterialLayersTabArgs args_{};
    Reader reader_;
    SharedPtr<ui::Frame> panel_;
    // 만든 차례다. 거꾸로 놓는다.
    UniquePtr<MaterialTemporaryAsset> instance_;
    UniquePtr<MaterialInstanceEditing> editing_;
    SharedPtr<MaterialInstanceDetails> details_;
    // 화면을 만들지 못했다. 다시 하지 않는다.
    bool isBroken_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
