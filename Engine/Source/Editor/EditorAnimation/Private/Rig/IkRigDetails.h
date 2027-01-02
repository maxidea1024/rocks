#pragma once

#include "IkRigSelection.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct FieldSchema;
struct IkRigChain;
struct IkRigGoal;
struct TypeSchema;

} // namespace rocks

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCells;
class AssetStructEditing;
class EditDocuments;
class IkRigEdits;
class IkRigGoalDrag;
class IkRigState;
class IkRigTransformRows;

// IK Rig 창의 세부 창이다(Docs/Design/IkRig 6.11절). 마지막으로 만진 목록에서 고른 것을 보인다.
// 솔버는 객체를 그대로, 목표와 본의 솔버 설정은 대리 객체로 보인다. 목표와 사슬은 이름을 바꾸면
// 솔버도 바뀌므로 칸을 따로 짓고 IkRigEdits로 쓴다. 고른 것이 없으면 에셋의 미리 보기 설정이다.
// UI 스레드 전용이다.
//
// 사용 예(창이 details를 쥔다):
//   (void)details->Start({.state = &state, .edits = &edits, .cells = &cells, .drag = &drag,
//                         .documents = ...});
//   shown.instanceLayouts = details->Layouts();          // AssetDetailsArgs
//   content = extensions.MakeAssetDetails(shown);
//   details->Attach(content.Value());
//   ...
//   details->Update();                                   // 프레임마다, IkRigState::Update 뒤에
class IkRigDetails final : public EnableSharedFromThis<IkRigDetails> {
public:
    // 포인터는 Release까지 산다.
    struct StartArgs {
        IkRigState* state = nullptr;
        IkRigEdits* edits = nullptr;
        AnimationCells* cells = nullptr;
        // viewport와 함께 쓰는 목표 끌기다.
        IkRigGoalDrag* drag = nullptr;
        // rig의 문서를 담은 목록이다.
        EditDocuments* documents = nullptr;
    };

    // 보이는 것의 종류다.
    enum class View : uint8 {
        Asset,
        Bones,
        Goals,
        Chains,
        Solvers,
        GoalSettings,
        BoneSettings
    };

    explicit IkRigDetails(Allocator& allocator) noexcept;
    ~IkRigDetails() noexcept;

    IkRigDetails(const IkRigDetails&) = delete;
    IkRigDetails& operator=(const IkRigDetails&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 할당 실패.
    Result<void> Start(const StartArgs& args) noexcept;
    // content에 대상을 줄 길을 잡는다. content는 Release까지 산다. 처음 대상은 rig여야 한다.
    void Attach(const AssetDetailsContent& content) noexcept {
        content_ = &content;
    }

    // 그 뒤 남은 행은 아무 일도 하지 않는다. content의 release보다 먼저 부른다.
    void Release() noexcept;

    // 이 객체의 것이다. 속성 화면이 놓일 때까지 이 객체도 살아야 한다.
    Span<const InspectorInstanceLayout> Layouts() const noexcept {
        return Span<const InspectorInstanceLayout>(layouts_, LayoutCount);
    }

    // 고른 것이나 rig가 바뀌었으면 대상과 행을 맞춘다. 값을 끄는 동안에는 대상을 바꾸지 않고 다음에
    // 다시 본다.
    // 바뀐 변환은 프레임마다 보인다.
    void Update() noexcept;

    View Shown() const noexcept {
        return shown_->view;
    }

    // 본과 목표의 변환 행이다. Start 전에는 null이다. 미리 보기를 지은 뒤 SetReadBone을 부른다.
    const SharedPtr<IkRigTransformRows>& Transforms() const noexcept {
        return transforms_;
    }

private:
    static constexpr usize LayoutCount = 3;

    // 보이는 것이다. 행의 칸이 함께 쥐므로, 늦게 온 값도 그때 고른 것에 쓴다.
    struct Items {
        explicit Items(Allocator& allocator) noexcept
            : names(allocator), settings(allocator), solvers(allocator) {
        }

        bool operator==(const Items& other) const noexcept;

        View view = View::Asset;
        // 본, 목표, 사슬의 이름이다.
        Array<Name> names;
        Array<IkRigSettingKey> settings;
        Array<ObjectHandle> solvers;
    };

    enum class GoalNumber : uint8 {
        PositionAlpha,
        RotationAlpha,
        Size,
        Thickness
    };
    enum class ChainField : uint8 {
        StartBone,
        EndBone,
        Goal
    };

    using ElementResult = Result<SharedPtr<ui::Element>>;
    using ItemsPtr = SharedPtr<const Items>;

    void FollowSelection() noexcept;
    Result<void> Collect(Items& out) const noexcept;
    Result<void> Show(ItemsPtr items) noexcept;
    Result<void> ShowSettings(const Items& items) noexcept;
    bool CanEdit() const noexcept;

    // ---- 배치 ----

    Result<void> CustomizeRig(InspectorLayoutBuilder& layout) noexcept;
    Result<void> CustomizeSolver(InspectorLayoutBuilder& layout) noexcept;
    Result<void> CustomizeSetting(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddAssetRows(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddBoneRows(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddGoalRows(InspectorLayoutBuilder& layout) noexcept;
    // 보이는 본이나 목표의 변환 행이다.
    Result<void> AddTransformRows(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddChainRows(InspectorLayoutBuilder& layout) noexcept;
    // type의 field를 이름과 도움말로 쓰는 행이다.
    static Result<InspectorCustomRow> MakeRow(const TypeSchema& type, StringView field,
                                              InspectorRowFactory&& make) noexcept;
    // 이 객체가 살아 있을 때만 make(IkRigDetails&, Allocator&)를 부른다.
    template <class Make>
    InspectorRowFactory MakeFactory(Make make) noexcept;
    Result<InspectorCustomRow> MakeNumberRow(GoalNumber number) noexcept;

    // ---- 칸 ----

    ElementResult MakeNameCell(Allocator& allocator) noexcept;
    ElementResult MakeGoalBoneCell(Allocator& allocator) noexcept;
    ElementResult MakeNumberCell(GoalNumber number, Allocator& allocator) noexcept;
    ElementResult MakeModeCell(Allocator& allocator) noexcept;
    ElementResult MakeChainCell(ChainField field, Allocator& allocator) noexcept;
    ElementResult MakeMeshCell(Allocator& allocator) noexcept;

    // ---- 값 ----

    // 보이는 목표나 사슬마다 read(const T&)를 부른다. 없어진 것은 건너뛴다.
    template <class Read>
    void ReadGoals(const Items& items, Read&& read) const noexcept;
    template <class Read>
    void ReadChains(const Items& items, Read&& read) const noexcept;
    Optional<double> ReadNumber(const Items& items, GoalNumber number,
                                bool& isMixed) const noexcept;
    void WriteNumber(const Items& items, GoalNumber number, double value) noexcept;
    void WriteName(const Items& items, StringView text) noexcept;
    // 미리 보기 메시의 본이다. 메시가 없으면 더하지 않는다.
    Result<void> ListBones(Array<Name>& out) const noexcept;
    // 본이나 목표의 이름을 글로 준다.
    Result<void> ListNames(bool isBone, Array<String>& out) const noexcept;
    void RefreshCells() noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    const AssetDetailsContent* content_ = nullptr;
    UniquePtr<AssetStructEditing> settings_;
    SharedPtr<IkRigTransformRows> transforms_;
    InspectorInstanceLayout layouts_[LayoutCount]{};
    // 마지막으로 지을 때의 것이다.
    InspectorRowUi rowUi_{};
    InspectorRefreshRequest refresh_{};
    ItemsPtr shown_;
    // 마지막으로 맞춘 고른 것과 rig의 번호다.
    uint64 seenSelection_ = 0;
    uint64 seenRig_ = 0;
    // 마지막으로 적은 오류다. 같은 오류를 프레임마다 적지 않는다.
    ErrorCode problem_ = ErrorCode::None;
};

} // namespace rocks::editor
