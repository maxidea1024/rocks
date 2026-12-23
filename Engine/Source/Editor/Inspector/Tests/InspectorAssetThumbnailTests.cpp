#include "InspectorTestFixture.h"

#include "../../EditorFramework/Tests/AssetThumbnailTestSupport.h"
#include "../Private/Editors/InspectorAssetLine.h"
#include "../Private/Editors/InspectorAssetThumbnail.h"

#include <Base/Compiler.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Thumbnails/AssetThumbnail.h>
#include <Inspector/InspectorObjectEntryBox.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Loc.h>
#include <UiFramework/Layout/Frame.h>

// Inspector 에셋 칸의 썸네일 시험이다(Docs/Design/RocksStrata 52.4절 10): 값의 그림, 빈 값은 빈
// 바탕, 두 번 누르면 열기, 썸네일 오른쪽의 콤보·단추·customContent, 서비스가 없으면 한 줄. 그림은
// 가짜 일감이 만든다.
#if ROCKS_WITH_EDITOR_DATA

namespace inspector_asset_thumbnail_tests_file {

using namespace rocks;
using namespace asset_thumbnail_test;
using editor::InspectorAssetLine;
using editor::InspectorAssetThumbnail;
using editor::InspectorObjectEntryArgs;
using editor::InspectorObjectEntryBox;
using editor::InspectorRowUi;
using editor::ShellAssetBrowsing;
using inspector_test_fixture::InspectorTestShaper;

// 칸의 첫 자식이 에셋 줄이다.
constexpr usize LineChild = 0;
// 서비스가 있는 줄은 썸네일과 오른쪽 세로 줄이고, 없는 줄은 콤보와 단추 둘이다.
constexpr usize ThumbnailLineChildren = 2;
constexpr usize PlainLineChildren = 3;
// 세로 줄은 콤보, 단추 줄, customContent다.
constexpr usize SideChild = 1;
constexpr usize SideContentChild = 2;
constexpr uint8 SingleClick = 1;
constexpr uint8 DoubleClick = 2;

// 값 하나를 칸으로 보는 장면이다. 칸은 서비스보다 먼저 놓는다.
struct CellBench {
    CellBench() noexcept : browsing(rig.env.allocator) {
        auto madeShaper =
            SharedPtr<InspectorTestShaper>::TryMake(rig.env.allocator, rig.env.allocator);
        ready = rig.Prepare() && madeShaper.IsOk();
        if (!ready) {
            return;
        }

        shaper = madeShaper.Value();
        auto registered = rig.kinds.Register(
            {.type = GeneratedType<EditableAsset>::Id(),
             .displayName = Invariant("Editable"),
             .icon = ui::VectorImageKey::FromPath("AssetBrowser/Asset"),
             .open = editor::AssetOpener::CreateLambda([this](AssetId asset) noexcept {
                 opened = asset;
                 ++opens;
                 return Result<void>::Success();
             })});
        ready = registered.IsOk();
        if (ready) {
            kind = Move(registered.Value());
        }
    }

    SharedPtr<InspectorObjectEntryBox> MakeBox(editor::AssetThumbnailService* thumbnails,
                                               SharedPtr<ui::Element> content = {}) noexcept {
        InspectorObjectEntryArgs args{
            .allowedType = GeneratedType<EditableAsset>::Id(),
            .current = Delegate<ObjectHandle()>::CreateLambda([this]() noexcept { return value; }),
            .onChanged = Delegate<void(ObjectHandle)>::CreateLambda(
                [this](ObjectHandle object) noexcept { value = object; })};
        args.customContent = Move(content);
        auto made =
            InspectorObjectEntryBox::Make(rig.env.allocator,
                                          InspectorRowUi{.shaper = shaper,
                                                         .fontSize = editor::InspectorValueFontSize,
                                                         .assets = {.assets = &rig.scene.session,
                                                                    .browsing = &browsing,
                                                                    .kinds = &rig.kinds,
                                                                    .thumbnails = thumbnails}},
                                          Move(args));
        CHECK(made.IsOk());
        return made ? made.Value() : SharedPtr<InspectorObjectEntryBox>{};
    }

    void SetValue(uint64 id) noexcept {
        value = RepresentativeOf(rig.scene.session.Packages(), id);
        CHECK(!value.IsNull());
    }

    ThumbnailRig rig;
    ShellAssetBrowsing browsing;
    SharedPtr<ui::TextShaper> shaper;
    editor::AssetKindToken kind;
    ObjectHandle value;
    AssetId opened;
    uint32 opens = 0;
    bool ready = false;
};

InspectorAssetLine* LineOf(InspectorObjectEntryBox& box) noexcept {
    return ui::ElementCast<InspectorAssetLine>(box.ChildAt(LineChild));
}

bool Press(InspectorAssetThumbnail& thumbnail, input::MouseButton button, uint8 clicks) noexcept {
    return thumbnail
        .OnPointerEvent({.type = ui::PointerEventType::Down,
                         .position = {},
                         .button = button,
                         .clickCount = clicks})
        .handled;
}

// 값의 그림이 보이고, 값을 바꾸면 그 에셋의 그림으로 바뀐다. 빈 값은 그림이 없다.
TEST(InspectorAssetThumbnail_ShowsCurrentValue) {
    CellBench bench;
    REQUIRE(bench.ready);
    // 그림을 미리 만들어 둔다(칸은 이미 있는 그림을 바로 보인다).
    const AssetThumbnailToken axle = bench.rig.Request(AxleId);
    const AssetThumbnailToken wheel = bench.rig.Request(WheelId);
    bench.rig.Settle();
    REQUIRE(bench.rig.StateOf(AxleId) == AssetThumbnailState::Ready);

    const SharedPtr<InspectorObjectEntryBox> box = bench.MakeBox(bench.rig.service.Get());
    REQUIRE(box);
    InspectorAssetLine* line = LineOf(*box);
    REQUIRE(line != nullptr);
    REQUIRE(line->Thumbnail() != nullptr);
    CHECK(line->ChildCount() == ThumbnailLineChildren);
    CHECK(!line->Thumbnail()->Picture().HasImage());

    bench.SetValue(AxleId);
    REQUIRE(box->Refresh());
    CHECK(line->Thumbnail()->Picture().HasImage());

    bench.SetValue(WheelId);
    REQUIRE(box->Refresh());
    CHECK(line->Thumbnail()->Picture().HasImage());

    bench.value = ObjectHandle{};
    REQUIRE(box->Refresh());
    CHECK(!line->Thumbnail()->Picture().HasImage());
}

// 왼쪽 단추로 두 번 누를 때만 연다. 빈 값은 열지 않는다.
TEST(InspectorAssetThumbnail_DoubleClickOpensAsset) {
    CellBench bench;
    REQUIRE(bench.ready);
    const SharedPtr<InspectorObjectEntryBox> box = bench.MakeBox(bench.rig.service.Get());
    REQUIRE(box);
    REQUIRE(LineOf(*box) != nullptr);
    REQUIRE(LineOf(*box)->Thumbnail() != nullptr);
    InspectorAssetThumbnail& thumbnail = *LineOf(*box)->Thumbnail();
    CHECK(!Press(thumbnail, input::MouseButton::Left, DoubleClick));
    CHECK(bench.opens == 0u);

    bench.SetValue(AxleId);
    REQUIRE(box->Refresh());
    CHECK(!Press(thumbnail, input::MouseButton::Left, SingleClick));
    CHECK(!Press(thumbnail, input::MouseButton::Right, DoubleClick));
    CHECK(bench.opens == 0u);
    CHECK(Press(thumbnail, input::MouseButton::Left, DoubleClick));
    CHECK(bench.opens == 1u);
    CHECK(bench.opened == FixedId(AxleId));
}

// customContent는 썸네일이 있으면 단추 아래이고, 없으면 칸 아래 줄이다.
TEST(InspectorAssetThumbnail_PlacesCustomContent) {
    CellBench bench;
    REQUIRE(bench.ready);
    Allocator& allocator = bench.rig.env.allocator;
    auto beside = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto below = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    REQUIRE(beside);
    REQUIRE(below);
    const SharedPtr<InspectorObjectEntryBox> withPicture =
        bench.MakeBox(bench.rig.service.Get(), beside.Value());
    REQUIRE(withPicture);
    CHECK(withPicture->ChildCount() == 1u);
    InspectorAssetLine* line = LineOf(*withPicture);
    REQUIRE(line != nullptr);
    auto* side = ui::ElementCast<ui::StackPanel>(line->ChildAt(SideChild));
    REQUIRE(side != nullptr);
    REQUIRE(side->ChildCount() == SideContentChild + 1);
    CHECK(side->ChildAt(SideContentChild) == beside.Value().Get());

    const SharedPtr<InspectorObjectEntryBox> plain = bench.MakeBox(nullptr, below.Value());
    REQUIRE(plain);
    CHECK(plain->ChildCount() == 2u);
    line = LineOf(*plain);
    REQUIRE(line != nullptr);
    CHECK(line->Thumbnail() == nullptr);
    CHECK(line->ChildCount() == PlainLineChildren);
    CHECK(line->AddContent(beside.Value(), 0.0f).Error() == ErrorCode::Unsupported);
}

} // namespace inspector_asset_thumbnail_tests_file

#endif
