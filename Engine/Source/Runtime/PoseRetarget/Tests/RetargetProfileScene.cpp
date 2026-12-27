#include "RetargetProfileScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Move.h>
#include <IkRig/IkRig.generated.h>
#include <Object/ValueSame.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/RetargetRunner.h>

namespace rocks::retarget_test {

uint32 RetargetProfileScene::AddProfile(StringView name, StringView parent) noexcept {
    RetargetProfile profile(env.allocator);
    profile.name = Intern(name);
    profile.parent = Intern(parent);
    Array<RetargetProfile>& profiles = Retarget().profiles;
    ready = ready && profiles.TryPushBack(Move(profile)).IsOk();
    return static_cast<uint32>(profiles.Size() - 1);
}

void RetargetProfileScene::Override(uint32 profile, StringView step, StringView chain,
                                    StringView field, StringView value) noexcept {
    RetargetOverride change(env.allocator);
    change.step = Intern(step);
    change.chain = Intern(chain);
    ready = ready && change.field.TryAssign(field).IsOk() && change.value.TryAssign(value).IsOk() &&
            Profile(profile).overrides.TryPushBack(Move(change)).IsOk();
}

void RetargetProfileScene::Drive(uint32 profile, StringView step, StringView chain,
                                 StringView field, StringView curve, StringView gameValue,
                                 StringView value) noexcept {
    Override(profile, step, chain, field, value);
    if (ready) {
        RetargetOverride& change = Profile(profile).overrides.Last();
        change.curve = Intern(curve);
        change.gameValue = Intern(gameValue);
    }
}

Name RetargetProfileScene::AddGameValue(StringView name, RetargetGameValueKind kind) noexcept {
    RetargetGameValueInfo info;
    info.name = Intern(name);
    info.kind = kind;
    ready = ready && Retarget().gameValues.TryPushBack(info).IsOk();
    return info.name;
}

SharedPtr<const RetargetTemplate>
RetargetProfileScene::BuildWith(std::initializer_list<StringView> names,
                                bool warnsIssues) noexcept {
    Name active[MaxActiveProfiles];
    usize count = 0;
    for (const StringView name : names) {
        if (count == MaxActiveProfiles) {
            ready = false;
            return {};
        }

        active[count++] = Intern(name);
    }

    RetargetBuildOptions options;
    options.usesDefaultProfiles = false;
    options.profiles = Span<const Name>(active, count);
    options.warnsIssues = warnsIssues;
    auto made = BuildRetargetTemplate(registry, access, Asset(), env.allocator, options);
    return made ? Move(made.Value()) : SharedPtr<const RetargetTemplate>();
}

void RetargetProfileScene::NameSteps(const AllRetargetSteps& steps) noexcept {
    steps.pelvis->name = Intern("Pelvis");
    steps.chains->name = Intern("Chains");
    steps.stretch->name = Intern("Stretch");
    steps.pole->name = Intern("Pole");
    steps.ik->name = Intern("IK");
    steps.pin->name = Intern("Pin");
    steps.copy->name = Intern("Copy");
    steps.filter->name = Intern("Filter");
    steps.additive->name = Intern("Additive");
    steps.root->name = Intern("Root");
    steps.goal->name = Intern("Goal");
    steps.blend->name = Intern("Blend");
    steps.offset->name = Intern("Offset");
    steps.scale->name = Intern("Scale");
    steps.weapon->name = Intern("Weapon");
    steps.stride->name = Intern("Stride");
    steps.plant->name = Intern("Plant");
    steps.floor->name = Intern("Floor");
}

Array<Transform3f> RetargetProfileScene::Play(const SharedPtr<const RetargetTemplate>& made,
                                              Span<const RetargetCurve> curves,
                                              Span<const RetargetGameValue> gameValues) noexcept {
    constexpr uint32 FrameCount = 6;
    Array<Transform3f> frames(env.allocator);
    const auto binding = made.Get() != nullptr ? BindTo(made) : SharedPtr<const RetargetBinding>();
    RetargetRunner runner(env.allocator);
    const usize bones = body.target.Count();
    if (binding.Get() == nullptr || !runner.Bind(binding) ||
        !frames.TryResize(bones * FrameCount)) {
        ready = false;
        return Array<Transform3f>(env.allocator);
    }

    RandomStream random(77);
    constexpr usize MaxCurves = 5;
    RetargetCurve given[MaxCurves] = {{Intern("speed_l"), 0.0f}};
    if (curves.Size() >= MaxCurves) {
        ready = false;
        return Array<Transform3f>(env.allocator);
    }

    for (usize index = 0; index < curves.Size(); ++index) {
        given[index + 1] = curves[index];
    }

    for (uint32 frame = 0; frame < FrameCount; ++frame) {
        body.source.ResetPose();
        PoseBody(body.source, random, 0.4, 10.0);
        const Array<Transform3f> component = body.source.PoseComponent();
        given[0].value = frame % 4 < 2 ? 0.0f : 100.0f;
        RetargetInput input;
        input.source = component.View();
        input.deltaSeconds = 1.0 / 30.0;
        input.curves = {given, curves.Size() + 1};
        input.gameValues = gameValues;
        ready =
            ready && runner.Run(input, frames.View().Slice(frame * bones, bones)).rejectedStep ==
                         RetargetResult::None;
    }

    return frames;
}

bool SamePoses(const Array<Transform3f>& left, const Array<Transform3f>& right) noexcept {
    return !left.IsEmpty() && detail::ValueSame<Array<Transform3f>>::Same(left, right);
}

} // namespace rocks::retarget_test
