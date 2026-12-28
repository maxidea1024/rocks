#pragma once

#include <AnimationGraph/AnimationValueType.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class NamePool;

} // namespace rocks

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationBlendCells;
class AnimationGraphMembersView;

// 재료다. 포인터가 가리키는 것은 Release까지 산다.
struct AnimationGraphAssetLayoutArgs {
    EditorPackageSet* packages = nullptr;
    NamePool* names = nullptr;
    AnimationBlendCells* cells = nullptr;
    SharedPtr<AnimationGraphMembersView> members{};
    AssetId asset{};
    ObjectHandle object{};
};

// AnimationGraph 에셋의 Inspector 배치다(Docs/Design/AnimationGraph 24.8.3절). Members에서
// 파라미터를 골랐으면 그 파라미터만 보인다: 이름, 타입, 기본값, 툴팁. 아니면 스켈레톤이다.
// parameters 배열은 보이지 않는다. 필드를 바로 쓰면 읽는 노드가 따라오지 않기 때문이다.
//
// 사용 예(AnimationGraphDetails):
//   layouts[1] = layout->MakeLayout();   // AssetDetailsArgs::instanceLayouts
//   layout->Start({.packages = &packages, ...});
//   layout->Sync();      // 에셋을 보이는 동안 프레임마다
//   layout->Release();
//
// 수명: 세부 내용을 놓은 뒤 놓는다. 줄의 요소는 더 오래 살아도 된다. UI 스레드 전용이다.
class AnimationGraphAssetLayout final : public EnableSharedFromThis<AnimationGraphAssetLayout> {
public:
    explicit AnimationGraphAssetLayout(Allocator& allocator) noexcept;
    ~AnimationGraphAssetLayout() noexcept;

    AnimationGraphAssetLayout(const AnimationGraphAssetLayout&) = delete;
    AnimationGraphAssetLayout& operator=(const AnimationGraphAssetLayout&) = delete;

    // 이 객체를 부르는 배치다. 보기를 놓을 때까지 둘 다 산다. Start 전에는 에셋을 보인다.
    InspectorInstanceLayout MakeLayout() noexcept;

    void Start(AnimationGraphAssetLayoutArgs&& args) noexcept;
    void Release() noexcept;

    // 고른 파라미터나 그 타입이 바뀌었으면 다시 짓게 하고, 값만 바뀌었으면 칸을 맞춘다.
    void Sync() noexcept;
    bool NeedsSync() const noexcept;

private:
    // 보이는 파라미터다. 없으면 member가 NoAnimationGraphMemberKey다.
    struct Shown {
        bool operator==(const Shown&) const noexcept = default;

        uint64 member = 0;
        uint32 index = 0;
        AnimationValueType type = AnimationValueType::Float;
    };

    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddDefaultValue(InspectorLayoutBuilder& layout) noexcept;
    // 파라미터의 필드 줄이다. field는 AnimationGraphParameter 안의 경로다.
    Result<void> AddFieldRow(InspectorLayoutBuilder& layout, StringView tag, StringView field,
                             Text&& name) noexcept;
    Result<SharedPtr<ui::Element>> MakeNameCell(Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeTypeCell(Allocator& allocator) noexcept;
    // 지금 보일 것이다. 문서의 알림은 멤버 목록이 다시 읽기 전에 올 수 있다. 고른 멤버의 번호가
    // 다른 파라미터를 가리키면 비어 있고, 목록이 맞을 때까지 기다린다.
    Optional<Shown> ReadShown() const noexcept;
    // 에셋의 편집 세대다.
    uint64 Edits() const noexcept;
    bool CanEdit() const noexcept;

    Allocator& allocator_;
    AnimationGraphAssetLayoutArgs args_{};
    // 마지막으로 지을 때의 것이다.
    InspectorRowUi rowUi_{};
    InspectorRefreshRequest refresh_{};
    Shown shown_{};
    // 칸을 마지막으로 맞춘 때다.
    uint64 shownEdits_ = 0;
    bool shownEditable_ = false;
};

} // namespace rocks::editor
