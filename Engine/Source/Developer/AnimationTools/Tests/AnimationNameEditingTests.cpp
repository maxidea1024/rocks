#include <Animation/Tests/ClipTestSupport.h>
#include <AnimationTools/AnimationAdditiveTag.h>
#include <AnimationTools/AnimationNameEditing.h>
#include <AnimationTools/AnimationSlotTag.h>
#include <AnimationTools/AnimationTypeHooks.h>
#include <AnimationTools/NameReplacePlan.h>
#include <Base/InitializerList.h>
#include <Core/Text/String.h>

// 클립과 커브 정보의 이름을 모으고 바꾸고 지우는 시험이다(Docs/Design/MeshEditor 17.12절 MX9h1):
// 종류마다의 이름, 나머지 값이 그대로, 커브 정보의 합치기, 저장 태그.
namespace animation_name_editing_tests_file {

using namespace rocks;
using namespace rocks::clip_test;

namespace {

struct NameRig {
    NameRig() noexcept
        : names(allocator), clip(allocator), curves(allocator), found(allocator), plan(allocator) {
        CHECK(names.Initialize());
    }

    // 이벤트 Step·Jump·step과 마커 Foot_L·Foot_R, 커브 Smile·Blink를 넣는다.
    bool Fill() noexcept {
        for (const StringView text :
             {StringView("Step"), StringView("Jump"), StringView("step"), StringView("Step")}) {
            ClipEvent event;
            event.name = Intern(names, text);
            event.time = static_cast<float>(clip.events.Size());
            event.type = Intern(names, "Step");
            if (!clip.events.TryPushBack(Move(event))) {
                return false;
            }
        }

        for (const StringView text : {StringView("Foot_L"), StringView("Foot_R")}) {
            ClipSyncMarker marker;
            marker.name = Intern(names, text);
            marker.time = static_cast<float>(clip.syncMarkers.Size()) + 0.5f;
            if (!clip.syncMarkers.TryPushBack(marker)) {
                return false;
            }
        }

        for (const StringView text : {StringView("Smile"), StringView("Blink")}) {
            ClipCurve curve(allocator);
            curve.name = Intern(names, text);
            if (!clip.source.curves.TryPushBack(Move(curve))) {
                return false;
            }
        }

        return true;
    }

    bool AddCurve(StringView name, bool material, bool morph, uint32 maxLod) noexcept {
        SkeletonCurveInfo curve(allocator);
        curve.name = Intern(names, name);
        curve.isMaterial = material;
        curve.isMorphTarget = morph;
        curve.maxLod = maxLod;
        return curves.TryPushBack(Move(curve)).IsOk();
    }

    bool Replace(AnimationNameKind kind, StringView find, StringView to, bool allowsUsed) noexcept {
        found.Clear();
        if (!CollectClipNames(clip, kind, found) ||
            !plan.Make(names, found.View(),
                       {.match = {.find = find}, .replace = to, .allowsUsed = allowsUsed})) {
            return false;
        }

        ReplaceClipNames(clip, kind, plan);
        return true;
    }

    bool ReplaceCurves(StringView find, StringView to) noexcept {
        found.Clear();
        if (!CollectCurveInfoNames(curves.View(), found) ||
            !plan.Make(names, found.View(),
                       {.match = {.find = find}, .replace = to, .allowsUsed = true})) {
            return false;
        }

        ReplaceCurveInfoNames(curves, plan);
        return true;
    }

    // 이름을 쉼표로 이은 글이 expected인지다.
    template <class Item>
    bool Lists(const Array<Item>& items, StringView expected) noexcept {
        String text(allocator);
        for (const Item& item : items) {
            const auto name = names.Acquire(item.name);
            if (!name || (!text.IsEmpty() && !text.TryAppend(",")) ||
                !text.TryAppend(name.Value().View())) {
                return false;
            }
        }

        return text.View() == expected;
    }

    SystemAllocator allocator;
    NamePool names;
    AnimationClip clip;
    Array<SkeletonCurveInfo> curves;
    Array<Name> found;
    NameReplacePlan plan;
};

} // namespace

// 종류마다 이름을 한 번씩 모은다. 대소문자만 다른 이벤트는 따로다.
TEST(AnimationNameEditing_CollectsClipNames) {
    NameRig rig;
    REQUIRE(rig.Fill() && rig.clip.events.TryPushBack(ClipEvent{}));
    REQUIRE(CollectClipNames(rig.clip, AnimationNameKind::Notify, rig.found));
    CHECK(rig.found.Size() == 3u && rig.found[0] == Intern(rig.names, "Step") &&
          rig.found[1] == Intern(rig.names, "Jump"));
    rig.found.Clear();
    REQUIRE(CollectClipNames(rig.clip, AnimationNameKind::SyncMarker, rig.found));
    CHECK(rig.found.Size() == 2u && rig.found[1] == Intern(rig.names, "Foot_R"));
    rig.found.Clear();
    REQUIRE(CollectClipNames(rig.clip, AnimationNameKind::Curve, rig.found));
    CHECK(rig.found.Size() == 2u && rig.found[0] == Intern(rig.names, "Smile"));
}

// 고른 종류의 이름만 바뀌고 차례와 나머지 값은 그대로다.
TEST(AnimationNameEditing_ReplacesClipNames) {
    NameRig rig;
    REQUIRE(rig.Fill());
    REQUIRE(rig.Replace(AnimationNameKind::Notify, "step", "Jump", true));
    CHECK(rig.Lists(rig.clip.events, "Jump,Jump,Jump,Jump"));
    CHECK(rig.clip.events[2].time == 2.0f && rig.clip.events[2].type == Intern(rig.names, "Step"));
    REQUIRE(rig.Replace(AnimationNameKind::SyncMarker, "Foot_", "", true));
    CHECK(rig.Lists(rig.clip.syncMarkers, "L,R") && rig.clip.syncMarkers[1].time == 1.5f);
    REQUIRE(rig.Replace(AnimationNameKind::Curve, "Smile", "Blink", false));
    CHECK(rig.Lists(rig.clip.source.curves, "Smile,Blink") && rig.plan.Refusals().Size() == 1u);
    REQUIRE(rig.Replace(AnimationNameKind::Curve, "Smile", "Grin", false));
    CHECK(rig.Lists(rig.clip.source.curves, "Grin,Blink"));
}

// 대소문자까지 같은 것을 모두 지운다.
TEST(AnimationNameEditing_RemovesClipNames) {
    NameRig rig;
    REQUIRE(rig.Fill());
    const Name step[] = {Intern(rig.names, "Step")};
    RemoveClipNames(rig.clip, AnimationNameKind::Notify, step);
    CHECK(rig.Lists(rig.clip.events, "Jump,step") && rig.clip.events[1].time == 2.0f);
    const Name both[] = {Intern(rig.names, "Foot_R"), Intern(rig.names, "Foot_L")};
    RemoveClipNames(rig.clip, AnimationNameKind::SyncMarker, both);
    CHECK(rig.clip.syncMarkers.IsEmpty());
    const Name smile[] = {Intern(rig.names, "Smile"), Intern(rig.names, "Missing")};
    RemoveClipNames(rig.clip, AnimationNameKind::Curve, smile);
    CHECK(rig.Lists(rig.clip.source.curves, "Blink"));
}

// 컴포지션의 이벤트와 커브를 모으고 바꾼다. timeStretchCurve는 대소문자가 달라도 가리키던 커브를
// 따라간다.
TEST(AnimationNameEditing_ReplacesCompositionNames) {
    NameRig rig;
    AnimationComposition composition(rig.allocator);
    REQUIRE(rig.Fill());
    REQUIRE(CopyClipEvents(rig.clip.events.View(), composition.events));

    for (ClipCurve& curve : rig.clip.source.curves) {
        REQUIRE(composition.curves.TryPushBack(Move(curve)));
    }

    composition.timeStretchCurve = Intern(rig.names, "blink");
    REQUIRE(CollectCompositionNames(composition, AnimationNameKind::SyncMarker, rig.found));
    CHECK(rig.found.IsEmpty());
    REQUIRE(CollectCompositionNames(composition, AnimationNameKind::Notify, rig.found));
    REQUIRE(rig.found.Size() == 3u);
    REQUIRE(rig.plan.Make(rig.names, rig.found.View(),
                          {.match = {.find = "Jump"}, .replace = "Land", .allowsUsed = true}));
    ReplaceCompositionNames(composition, AnimationNameKind::Notify, rig.plan);
    CHECK(rig.Lists(composition.events, "Step,Land,step,Step"));
    CHECK(rig.Lists(composition.curves, "Smile,Blink"));

    rig.found.Clear();
    REQUIRE(CollectCompositionNames(composition, AnimationNameKind::Curve, rig.found));
    REQUIRE(rig.found.Size() == 2u);
    REQUIRE(rig.plan.Make(rig.names, rig.found.View(),
                          {.match = {.find = "Blink"}, .replace = "Wink"}));
    ReplaceCompositionNames(composition, AnimationNameKind::Curve, rig.plan);
    CHECK(rig.Lists(composition.curves, "Smile,Wink"));
    CHECK(composition.timeStretchCurve == Intern(rig.names, "Wink"));
}

// 지운 커브를 가리키던 timeStretchCurve는 비고, 가리키는 커브가 없는 것은 이름으로 다룬다.
TEST(AnimationNameEditing_RemovesCompositionNames) {
    NameRig rig;
    AnimationComposition composition(rig.allocator);
    REQUIRE(rig.Fill());
    for (ClipCurve& curve : rig.clip.source.curves) {
        REQUIRE(composition.curves.TryPushBack(Move(curve)));
    }

    composition.timeStretchCurve = Intern(rig.names, "smile");
    const Name blink[] = {Intern(rig.names, "Blink")};
    RemoveCompositionNames(composition, AnimationNameKind::Curve, blink);
    CHECK(rig.Lists(composition.curves, "Smile") && !composition.timeStretchCurve.IsNone());
    const Name smile[] = {Intern(rig.names, "Smile")};
    RemoveCompositionNames(composition, AnimationNameKind::Curve, smile);
    CHECK(composition.curves.IsEmpty() && composition.timeStretchCurve.IsNone());

    composition.timeStretchCurve = Intern(rig.names, "Lost");
    REQUIRE(CollectCompositionNames(composition, AnimationNameKind::Curve, rig.found));
    CHECK(rig.found.Size() == 1u && rig.found[0] == Intern(rig.names, "Lost"));
    RemoveCompositionNames(composition, AnimationNameKind::Curve, rig.found.View());
    CHECK(composition.timeStretchCurve.IsNone());
    REQUIRE(CopyClipEvents(rig.clip.events.View().Slice(0, 1), composition.events));
    const Name step[] = {Intern(rig.names, "Step")};
    RemoveCompositionNames(composition, AnimationNameKind::Notify, step);
    CHECK(composition.events.IsEmpty());
}

// 새 이름을 쓰던 커브 정보에 표시만 더하고, 바뀐 것끼리는 앞의 것에 더한다.
TEST(AnimationNameEditing_MergesCurveInfos) {
    NameRig rig;
    REQUIRE(rig.AddCurve("SmileA", true, false, 1) && rig.AddCurve("Grin", false, false, 2) &&
            rig.AddCurve("Blink", false, false, 3));
    REQUIRE(rig.ReplaceCurves("SmileA", "grin"));
    CHECK(rig.Lists(rig.curves, "Grin,Blink"));
    CHECK(rig.curves[0].isMaterial && !rig.curves[0].isMorphTarget && rig.curves[0].maxLod == 2);

    rig.curves.Clear();
    REQUIRE(rig.AddCurve("L_Brow", true, false, 1) && rig.AddCurve("Brow_L_", false, true, 2));
    REQUIRE(rig.ReplaceCurves("L_", ""));
    CHECK(rig.Lists(rig.curves, "Brow,Brow_") && rig.curves[0].maxLod == 1);
    rig.curves.Clear();
    REQUIRE(rig.AddCurve("L_Brow", true, false, 1) && rig.AddCurve("BrowL_", false, true, 2));
    REQUIRE(rig.ReplaceCurves("L_", ""));
    CHECK(rig.Lists(rig.curves, "Brow") && rig.curves[0].maxLod == 1 && rig.curves[0].isMaterial &&
          rig.curves[0].isMorphTarget);
}

// 이어 바뀌는 것은 합치지 않는다. 가려져 있던 이름과 빈 이름은 버린다.
TEST(AnimationNameEditing_KeepsChainedCurveInfos) {
    NameRig rig;
    REQUIRE(rig.AddCurve("Smile", true, false, 1) && rig.AddCurve("SmileX", false, true, 2) &&
            rig.AddCurve("smile", false, true, 3) && rig.AddCurve("", false, false, 4));
    REQUIRE(rig.ReplaceCurves("Smile", "SmileX"));
    CHECK(rig.Lists(rig.curves, "SmileX,SmileXX") && rig.curves[0].maxLod == 1 &&
          rig.curves[1].maxLod == 2 && !rig.curves[0].isMorphTarget);
    const Name removed[] = {Intern(rig.names, "smilex")};
    RemoveCurveInfoNames(rig.curves, removed);
    CHECK(rig.Lists(rig.curves, "SmileXX"));
}

// 저장하면 종류마다의 이름이 태그가 된다. 이름이 없으면 태그도 없다.
TEST(AnimationNameEditing_TagsNames) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterAnimationTypes(env.modules));
    ObjectRegistry& source = *env.source;
    ObjectHandle package;
    const ObjectHandle clip = MakeClip(env, 0x7a0, PackageKind::Editor, package);
    const ObjectHandle skeleton = MakeSkeleton(env, 0x7a1);
    REQUIRE(!clip.IsNull() && !skeleton.IsNull());
    AssetTypeHookTable table(env.allocator, env.types);
    Array<AssetTypeHookRegistration> tokens(env.allocator);
    REQUIRE(RegisterAnimationTypeHooks(nullptr, table, tokens));
    const auto collect = [&](ObjectHandle object, TypeId type, uint64 id,
                             AssetTagSink& sink) noexcept {
        return table
            .CollectTags(source, source.OwnerAccess(), object, type, asset_test::FixedId(id), sink)
            .IsOk();
    };
    {
        AssetTagSink none(env.allocator);
        REQUIRE(collect(clip, ClipType(), 0x7a0, none) &&
                collect(skeleton, SkeletonType(), 0x7a1, none));
        // 이름이 없어도 클립의 가산 종류와 스켈레톤의 슬롯 태그는 남는다.
        REQUIRE(none.Tags().Size() == 2u);
        CHECK(none.Tags()[1].key.View() == AnimationSlotTagKey &&
              none.Tags()[1].value.View() == NoAnimationSlotTagValue);
        CHECK(none.Tags()[0].key.View() == AnimationAdditiveTagKey &&
              none.Tags()[0].value.View() == AnimationAdditiveTagValue(AdditiveType::None));
    }

    REQUIRE(asset_test::WithBorrow<AnimationClip>(source, clip, [&](AnimationClip& value) noexcept {
        ClipEvent event;
        ClipEvent again;
        event.name = Intern(*source.Names(), "Step");
        again.name = event.name;
        ClipSyncMarker marker;
        marker.name = Intern(*source.Names(), "Foot_L");
        ClipCurve curve(source.ObjectAllocator());
        curve.name = Intern(*source.Names(), "Smile");
        value.additive.type = AdditiveType::MeshSpaceRotation;
        return value.events.TryPushBack(Move(event)) && value.events.TryPushBack(Move(again)) &&
               value.syncMarkers.TryPushBack(marker) &&
               value.source.curves.TryPushBack(Move(curve));
    }));
    AssetTagSink sink(env.allocator);
    REQUIRE(collect(clip, ClipType(), 0x7a0, sink));
    REQUIRE(sink.Tags().Size() == 4u);
    CHECK(sink.Tags()[0].key.View() == AnimationAdditiveTagKey &&
          sink.Tags()[0].value.View() == "MeshSpaceRotation");
    CHECK(sink.Tags()[1].key.View() == AnimationNameTagKey(AnimationNameKind::Curve) &&
          sink.Tags()[1].value.View() == "Smile");
    CHECK(sink.Tags()[2].key.View() == AnimationNameTagKey(AnimationNameKind::Notify) &&
          sink.Tags()[2].value.View() == "Step");
    CHECK(sink.Tags()[3].key.View() == AnimationNameTagKey(AnimationNameKind::SyncMarker) &&
          sink.Tags()[3].value.View() == "Foot_L");

    REQUIRE(asset_test::WithBorrow<Skeleton>(source, skeleton, [&](Skeleton& value) noexcept {
        SkeletonCurveInfo curve(source.ObjectAllocator());
        curve.name = Intern(*source.Names(), "Blink");
        AnimationSlotGroup group(source.ObjectAllocator());
        group.name = Intern(*source.Names(), "Body");
        return group.slots.TryPushBack(Intern(*source.Names(), "UpperBody")) &&
               value.slotGroups.TryPushBack(Move(group)) && value.curves.TryPushBack(Move(curve));
    }));
    AssetTagSink curves(env.allocator);
    REQUIRE(collect(skeleton, SkeletonType(), 0x7a1, curves));
    REQUIRE(curves.Tags().Size() == 2u);
    CHECK(curves.Tags()[0].value.View() == "Blink");
    CHECK(curves.Tags()[1].key.View() == AnimationSlotTagKey &&
          curves.Tags()[1].value.View() == "UpperBody");
    tokens.Clear();
}

} // namespace animation_name_editing_tests_file
