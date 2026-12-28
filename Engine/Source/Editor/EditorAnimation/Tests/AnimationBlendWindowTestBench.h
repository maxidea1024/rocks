#pragma once

#include "../Private/Blend/AnimationBlendDropTarget.h"
#include "../Private/Blend/AnimationBlendGridCommands.h"
#include "../Private/Blend/AnimationBlendMeasurements.h"
#include "AnimationBlendEditsTestBench.h"
#include "AnimationBlendGridTestBench.h"

#include <Animation/Blend/AnimationBlendAnalysis.h>
#include <Animation/ClipSource.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/CommonText.h>

#include <Base/InitializerList.h>

// 실제 블렌드 에셋에 격자 화면, 명령, 끌어 놓기를 이은 장면이다(Docs/Design/AnimationBlend
// 10.5.4, 10.5.5절). 창이 이 부품들을 잇는 순서와 같다.
namespace rocks::editor::animation_blend_window_test_support {

using namespace animation_blend_edits_test_support;
using animation_blend_grid_test_support::GridBenchBase;
using animation_blend_grid_test_support::Near;

// 시험의 클립보드다. 플랫폼의 함수에는 문맥이 없어 정적으로 둔다.
struct TestClipboard {
    static TestClipboard& Get() noexcept {
        static TestClipboard clipboard;
        return clipboard;
    }

    static Result<void> Read(String& out) noexcept {
        ++Get().reads;
        return Get().failsRead ? Result<void>::Failure(ErrorCode::IoError)
                               : out.TryAssign(Get().text.View());
    }

    static Result<void> Write(StringView text) noexcept {
        return Get().failsWrite ? Result<void>::Failure(ErrorCode::IoError)
                                : Get().text.TryAssign(text);
    }

    void Reset() noexcept {
        text.Clear();
        failsRead = false;
        failsWrite = false;
        reads = 0;
    }

    SystemAllocator allocator;
    String text{allocator};
    bool failsRead = false;
    bool failsWrite = false;
    int32 reads = 0;
};

// 셸의 공용 편집 셋이다.
struct TestShellCommands {
    explicit TestShellCommands(Allocator& allocator) noexcept
        : commands(allocator), set(allocator) {
        const auto control = [](input::Key key) noexcept {
            return ui::KeyChord{.key = key, .control = true};
        };
        auto registered = commands.RegisterSet(GenericCommandSetName, set);
        ready = Add(GenericCutCommand, ui::CommonText::Cut, control(input::Key::X)) &&
                Add(GenericCopyCommand, ui::CommonText::Copy, control(input::Key::C)) &&
                Add(GenericPasteCommand, ui::CommonText::Paste, control(input::Key::V)) &&
                Add(GenericDeleteCommand, ui::CommonText::Delete, {.key = input::Key::Delete}) &&
                Add(GenericDuplicateCommand, ui::CommonText::Duplicate, control(input::Key::D)) &&
                Add(GenericRenameCommand, ui::CommonText::Rename, {.key = input::Key::F2}) &&
                registered;
        if (registered) {
            token = Move(registered.Value());
        }
    }

    bool Add(Guid id, TextLiteral label, ui::KeyChord chord) noexcept {
        return set.Add(id, Text(label), Text(label), {.primary = chord, .secondary = {}}).IsOk();
    }

    EditorCommands commands;
    ui::CommandSet set;
    CommandSetToken token;
    bool ready = false;
};

struct BlendWindowBench {
    BlendWindowBench() noexcept : shell(assets.env.allocator), measurements(assets.env.allocator) {
        TestClipboard::Get().Reset();
        ready = assets.ready && shell.ready && Make();
    }

    ~BlendWindowBench() noexcept {
        if (commands) {
            commands->Release();
        }

        if (drops) {
            drops->Stop();
        }

        measurements.Release();
        if (grid) {
            grid->SetSource(nullptr);
        }
    }

    bool Make() noexcept {
        auto madeGrid = SharedPtr<AnimationBlendGrid>::TryMake(screen.allocator, screen.allocator,
                                                               screen.MakeShaper());
        if (!madeGrid ||
            !madeGrid.Value()->Initialize({.source = &assets.edits, .platform = Clipboard()})) {
            return false;
        }

        auto madeDrops =
            SharedPtr<AnimationBlendDropTarget>::TryMake(screen.allocator, screen.allocator);
        if (!madeDrops) {
            return false;
        }

        grid = madeGrid.Value();
        drops = madeDrops.Value();
        measurements.Start(assets.Packages(), assets.Asset(BlendId));
        return StartCommands(&shell.commands) && drops->Start(DropArgs()) && screen.SetRoot(grid) &&
               Refresh();
    }

    bool StartCommands(const EditorCommands* set) noexcept {
        auto made =
            SharedPtr<AnimationBlendGridCommands>::TryMake(screen.allocator, screen.allocator);
        if (!made) {
            return false;
        }

        commands = made.Value();
        return commands->Start(CommandArgs(set)).IsOk();
    }

    AnimationBlendDropTarget::StartArgs DropArgs() noexcept {
        return {.edits = &assets.edits,
                .measurements = &measurements,
                .packages = &assets.Packages(),
                .view = SharedPtr<AnimationBlendGridView>(grid, &View()),
                .onNotice = Notice()};
    }

    static ui::Platform Clipboard() noexcept {
        return {.readClipboardText = &TestClipboard::Read,
                .writeClipboardText = &TestClipboard::Write};
    }

    AnimationBlendGridCommands::StartArgs CommandArgs(const EditorCommands* set) noexcept {
        using AssetHandler = AnimationBlendGridCommands::AssetHandler;
        return {.grid = grid,
                .edits = &assets.edits,
                .shell = set,
                .platform = Clipboard(),
                .shaper = screen.MakeShaper(),
                .openAsset =
                    AssetHandler::CreateLambda([this](AssetId clip) noexcept { opened = clip; }),
                .browseAsset =
                    AssetHandler::CreateLambda([this](AssetId clip) noexcept { browsed = clip; }),
                .onNotice = Notice()};
    }

    Delegate<void(const Text&)> Notice() noexcept {
        return Delegate<void(const Text&)>::CreateLambda([this](const Text& text) noexcept {
            ++notices;
            lastNotice = text.Clone();
            // 알림이 창을 닫는 것과 같다.
            if (closesOnNotice) {
                CloseParts();
            }
        });
    }

    // 창이 닫힐 때처럼 부품을 떼고 놓는다.
    void CloseParts() noexcept {
        commands->Release();
        commands.Reset();
        drops->Stop();
        drops.Reset();
    }

    AnimationBlendGridView& View() const noexcept {
        return grid->View();
    }

    bool Refresh() noexcept {
        View().Refresh();
        return screen.Paint();
    }

    // 가로축 값 speed의 창 좌표다.
    Vec2 Place(double speed) const noexcept {
        const AnimationBlendGridView& view = View();
        return view.GetGeometry().render.Apply(
            view.Transform().ToLocal({speed, 0.0}, view.Transform().Area()));
    }

    bool Select(uint32 sample) noexcept {
        View().Select(Optional<uint32>(sample));
        return View().Selected() == Optional<uint32>(sample) && Refresh();
    }

    // Ctrl을 누른 채 key를 눌렀다 놓는다.
    bool Control(input::Key key) noexcept {
        return screen.Key(input::Key::LeftControl) && screen.Key(key) && screen.Key(key, false) &&
               screen.Key(input::Key::LeftControl, false);
    }

    // ---- 메뉴 ----

    static ui::MenuRow* FindRow(ui::Element* root, StringView text) noexcept {
        if (root == nullptr) {
            return nullptr;
        }

        if (auto* const row = ui::ElementCast<ui::MenuRow>(root);
            row != nullptr && row->LabelText() == text) {
            return row;
        }

        for (usize index = 0; index < root->ChildCount(); ++index) {
            if (ui::MenuRow* const found = FindRow(root->ChildAt(index), text)) {
                return found;
            }
        }

        return nullptr;
    }

    // 창 좌표 at을 오른쪽으로 누른다. 메뉴가 열렸으면 참이다.
    bool OpenMenu(Vec2 at) noexcept {
        return screen.Click(at, input::MouseButton::Right) && View().Menu()->IsOpen() &&
               screen.Paint();
    }

    ui::MenuRow* Row(StringView text) const noexcept {
        return FindRow(View().Menu()->MenuContent(), text);
    }

    bool HasRow(StringView text) const noexcept {
        return Row(text) != nullptr;
    }

    // 켜진 항목을 실행하고 메뉴를 닫는다. 꺼졌거나 없으면 거짓이다.
    bool Invoke(StringView text) noexcept {
        ui::MenuRow* const row = Row(text);
        const bool isEnabled = row != nullptr && row->IsEnabled();
        if (isEnabled) {
            row->Invoke();
        }

        View().Menu()->Close();
        return screen.Paint() && isEnabled;
    }

    // ---- 끌어 놓기 ----

    static AssetDragItem Item(StringView path, uint64 id) noexcept {
        return {.path = path, .asset = FixedId(id), .type = ObjectTypeIdOf<AnimationClip>()};
    }

    SharedPtr<AssetDragOperation> Drag(Span<const AssetDragItem> items) noexcept {
        auto made = SharedPtr<AssetDragOperation>::TryMake(screen.allocator, screen.allocator,
                                                           SharedPtr<ui::TextShaper>());
        return made && made.Value()->Initialize(items, Text::FromValue("Dragged"))
                   ? made.Value()
                   : SharedPtr<AssetDragOperation>();
    }

    SharedPtr<AssetDragOperation> Drag(const AssetDragItem& item) noexcept {
        return Drag(Span<const AssetDragItem>(&item, 1));
    }

    static ui::DragEvent EventAt(const SharedPtr<AssetDragOperation>& drag, Vec2 at,
                                 bool shift = false) noexcept {
        return {.pointer = ui::PointerEvent{ui::PointerEventType::Move, at},
                .modifiers = {.shift = shift},
                .operation = drag};
    }

    // 창이 놓을 때와 같은 순서다: 놓기 직전의 over, 놓기, leave.
    bool Drop(const SharedPtr<AssetDragOperation>& drag, Vec2 at, bool shift = false) noexcept {
        const ui::DragEvent event = EventAt(drag, at, shift);
        (void)View().OnDragOver(event);
        const bool isDropped = View().OnDrop(event);
        View().OnDragLeave(event);
        return Refresh() && isDropped;
    }

    // ---- 분석 ----

    // 스켈레톤을 root → foot으로 바꾸고, 가로축이 foot의 앞쪽 속도를 재게 한다.
    bool AnalyzeSpeed(StringView bone = "foot") noexcept {
        auto name = assets.env.names.TryIntern(bone);
        return name && AddBones() &&
               assets.Change<AnimationBlend>(assets.Asset(BlendId),
                                             [&](AnimationBlend& blend) noexcept {
                                                 if (!blend.analysis.TryResize(blend.axes.Size())) {
                                                     return false;
                                                 }

                                                 blend.analysis[0].function =
                                                     AnimationBlendAnalysisFunction::Velocity;
                                                 blend.analysis[0].axis =
                                                     AnimationBlendAnalysisAxis::PlusX;
                                                 blend.analysis[0].bone = name.Value();
                                                 return true;
                                             }) &&
               Refresh();
    }

    bool AddBones() noexcept {
        return assets.Change<Skeleton>(assets.Asset(SkeletonId), [&](Skeleton& skeleton) noexcept {
            skeleton.bones.bones.Clear();
            skeleton.bones.referencePose.Clear();
            skeleton.retargetModes.Clear();
            return AddBone(skeleton, "root", NoParentBone) && AddBone(skeleton, "foot", 0);
        });
    }

    bool AddBone(Skeleton& skeleton, StringView text, int32 parent) noexcept {
        auto name = assets.env.names.TryIntern(text);
        BoneInfo bone(assets.env.allocator);
        bone.name = name ? name.Value() : Name{};
        bone.parentIndex = parent;
        return name && skeleton.bones.bones.TryPushBack(Move(bone)) &&
               skeleton.bones.referencePose.TryPushBack(
                   Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One())) &&
               skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation);
    }

    // 클립 id의 foot이 초마다 앞으로 speed cm 가게 한다. 30프레임 1초다.
    bool SetSpeed(uint64 id, float speed) noexcept {
        Allocator& allocator = assets.env.allocator;
        auto foot = assets.env.names.TryIntern("foot");
        ClipSource source(allocator);
        source.frameCount = 30;
        ClipTrack track(allocator);
        if (!foot || !track.rotation.TryPushBack(Quat::Identity()) ||
            !track.scale.TryPushBack(Vec3::One())) {
            return false;
        }

        track.bone = foot.Value();
        for (uint32 frame = 0; frame <= source.frameCount; ++frame) {
            const float at = speed * static_cast<float>(frame) / 30.0f;
            if (!track.translation.TryPushBack(Vec3(at, 0.0f, 0.0f))) {
                return false;
            }
        }

        MemoryBulkSource bulk(allocator);
        ClipSourceData data(allocator);
        if (!source.tracks.TryPushBack(Move(track)) ||
            !StoreClipSource(source, bulk, assets.env.names, data)) {
            return false;
        }

        for (ClipBoneTrack& stored : data.boneTracks) {
            if (!Stage(id, bulk, stored.translation) || !Stage(id, bulk, stored.rotation) ||
                !Stage(id, bulk, stored.scale)) {
                return false;
            }
        }

        return assets.Change<AnimationClip>(assets.Asset(id), [&](AnimationClip& clip) noexcept {
            clip.source = Move(data);
            return true;
        });
    }

    bool Stage(uint64 id, MemoryBulkSource& bulk, BulkDataRef& ref) noexcept {
        const auto bytes = bulk.ReadBulk(ref);
        Array<uint8> copy(assets.env.allocator);
        if (!bytes || !copy.TryAppend(bytes.Value())) {
            return false;
        }

        auto staged = assets.Packages().StageBulk(FixedId(id), Move(copy));
        ref = staged ? staged.Value() : ref;
        return staged.IsOk();
    }

    EditsBench assets;
    GridBenchBase screen;
    TestShellCommands shell;
    AnimationBlendMeasurements measurements;
    SharedPtr<AnimationBlendDropTarget> drops;
    SharedPtr<AnimationBlendGrid> grid;
    SharedPtr<AnimationBlendGridCommands> commands;
    AssetId opened{};
    AssetId browsed{};
    Text lastNotice;
    int32 notices = 0;
    bool closesOnNotice = false;
    bool ready = false;
};

} // namespace rocks::editor::animation_blend_window_test_support
