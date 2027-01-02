#pragma once

#include "MakePrefabOptions.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks::ui {

class Element;
class MessageDialog;

} // namespace rocks::ui

namespace rocks::editor {

class EditorWorldSource;
class MakePrefabDialog;
struct LevelEditorMenuContext;

// 메뉴의 Create Prefab이 하는 일이다(Docs/Design/Prefab/42-Pf10gMakePrefab.ko.md — UE
// FLevelInstanceEditorModule의 Create Level Instance): 기준점을 묻는 창(설정이 끄면 건너뛴다), 새
// 에셋의 경로를 묻는 창, 만들기. 만들지 못하면 까닭을 창으로 알린다.
//
// 사용 예(메뉴 항목):
//   flow_.Start(*args_.owner, *args_.source, *args_.context, selected.View());
//
// 수명: Start에 준 것은 이 객체보다 오래 산다. 놓으면 묻고 있는 창을 닫고 만들지 않는다. UI 스레드
// 전용이다.
class MakePrefabFlow final {
public:
    explicit MakePrefabFlow(Allocator& allocator) noexcept;
    ~MakePrefabFlow() noexcept;

    MakePrefabFlow(const MakePrefabFlow&) = delete;
    MakePrefabFlow& operator=(const MakePrefabFlow&) = delete;

    // 지금 source에서 prefab을 만들 수 있는지다. 열린 레벨이 없거나, 도는 게임의 World이거나, 에셋
    // 서비스가 없으면 거짓이다.
    bool CanStart(EditorWorldSource& source, const LevelEditorMenuContext& context) const noexcept;

    // actors로 만들기를 시작한다. 앞서 묻던 창은 닫는다. 창을 띄우지 못하면 Warning을 남긴다.
    void Start(const ui::Element& owner, EditorWorldSource& source,
               const LevelEditorMenuContext& context, Span<const ObjectHandle> actors) noexcept;

    // 묻고 있는 창을 답 없이 닫는다.
    void Cancel() noexcept;

    // 기준점을 묻고 있는 창이다(없으면 null — self-check가 답한다).
    MakePrefabDialog* Options() const noexcept {
        return options_.Get();
    }

private:
    // 경로 창이 답할 때 이 객체가 아직 있는지 보는 마커다.
    struct PathToken {};

    Result<void> AskOptions(const MakePrefabOptions& initial) noexcept;
    void HandleOptions(bool confirmed, const MakePrefabOptions& chosen) noexcept;
    void AskPath() noexcept;
    void Make(StringView path) noexcept;
    void ShowFailure(Text&& message) noexcept;

    Allocator& allocator_;
    const ui::Element* owner_ = nullptr;
    EditorWorldSource* source_ = nullptr;
    const LevelEditorMenuContext* context_ = nullptr;
    Array<ObjectHandle> actors_;
    MakePrefabOptions chosen_;
    UniquePtr<MakePrefabDialog> options_;
    SharedPtr<PathToken> path_;
};

} // namespace rocks::editor
