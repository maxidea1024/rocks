#include "SlotClipRig.h"
#include "SlotLayerLogTestSupport.h"

#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Object/FunctionCall.h>
#include <Object/TypeRegistry.h>
#include <WorldIntegration/Components/AnimationCompositionScriptStatus.generated.h>
#include <math.h>

#include <Base/InitializerList.h>

// Sparks에 보이는 컴포지션 함수와 이벤트의 시험이다(Docs/Design/AnimationComposition 6.11,
// 11.2절). 함수는 Sparks 호스트처럼 리플렉션으로 부르고, 같은 일을 하는 C++ 함수와 견준다. 생성된
// schema로 Sparks 원본이 컴파일되는지는 SparksToolsBindingTests.cpp가 본다.
namespace rocks::test {
namespace skeletal_mesh_composition_script_tests_file {

using namespace composition_component_fixture;
using Phase = ClipEventPhase;
using ScriptStatus = AnimationCompositionScriptStatus;

constexpr double SmallStep = 0.125;
// String이 할당해야만 담을 수 있는 길이의 이름이다.
constexpr StringView LongName =
    "ASectionNameThatIsMuchLongerThanAnyTextThatCouldFitInsideTheStringObjectItself";

// 스크립트용 이벤트 하나다. text는 섹션이나 이벤트 이름, type은 이벤트 종류다.
struct ScriptSeen {
    explicit ScriptSeen(Allocator& allocator) noexcept : text(allocator), type(allocator) {
    }

    Seen value;
    String text;
    String type;
};

// 스크립트용 이벤트를 순서대로 적는다. 바로 앞의 기록이 같은 C++ 이벤트인지도 본다.
struct ScriptRecorder {
    ScriptRecorder(Allocator& allocator, const Recorder& native) noexcept
        : allocator_(&allocator), native_(&native), seen(allocator) {
    }

    bool Attach(SkeletalMeshComponent& component) noexcept {
        return component.scriptAnimationCompositionChanged
                   .TryAddLambda([this](const AnimationCompositionChange& change,
                                        const String& section) noexcept {
                       Seen value = Change(change.handle, change.kind, change.interrupted);
                       value.reason = change.reason;
                       value.name = change.section;
                       Add(value, section.View(), {});
                   })
                   .IsOk() &&
               component.scriptClipEvent
                   .TryAddLambda([this](const String& name, const String& type,
                                        const SkeletalMeshClipEvent& event) noexcept {
                       Add(Fired(event.composition, event.phase, event.name, event.immediate),
                           name.View(), type.View());
                   })
                   .IsOk();
    }

    void Add(const Seen& value, StringView text, StringView type) noexcept {
        followsNative = followsNative && !native_->seen.IsEmpty() &&
                        native_->seen[native_->seen.Size() - 1] == value;
        ScriptSeen entry(*allocator_);
        entry.value = value;
        ready = ready && entry.text.TryAssign(text).IsOk() && entry.type.TryAssign(type).IsOk() &&
                seen.TryPushBack(Move(entry)).IsOk();
    }

    // value를 text와 함께 받았는지다.
    bool Has(const Seen& value, StringView text, StringView type = {}) const noexcept {
        for (const ScriptSeen& entry : seen) {
            if (entry.value == value && entry.text.View() == text && entry.type.View() == type) {
                return true;
            }
        }

        return false;
    }

    bool Has(const Seen& value) const noexcept {
        for (const ScriptSeen& entry : seen) {
            if (entry.value == value) {
                return true;
            }
        }

        return false;
    }

    // C++ 처리기가 받은 것을 AllEnded만 빼고 같은 순서로 모두 받았는지다.
    bool MatchesNative() const noexcept {
        usize index = 0;
        for (const Seen& value : native_->seen) {
            if (value.source == Seen::Source::AllEnded) {
                continue;
            }

            if (index == seen.Size() || !(seen[index].value == value)) {
                return false;
            }

            ++index;
        }

        return ready && followsNative && index == seen.Size();
    }

private:
    Allocator* allocator_;
    const Recorder* native_;

public:
    Array<ScriptSeen> seen;
    bool followsNative = true;
    bool ready = true;
};

struct ScriptRig : ClipRig {
    // 기본 Rig의 World에는 이름 pool이 없다. withNames면 에셋과 같은 pool을 쓰는 World로 바꾼다.
    explicit ScriptRig(bool withNames = true) noexcept : scripts(fixture.allocator, recorder) {
        ready = ready && (!withNames || UseNames()) &&
                With([&](SkeletalMeshComponent& c) noexcept { return scripts.Attach(c); });
    }

    ~ScriptRig() noexcept {
        // 이름 pool이 World보다 먼저 사라지지 않게 한다.
        fixture.world.Reset();
    }

    bool UseNames() noexcept {
        fixture.world.Reset();
        WorldDesc desc;
        desc.name = "CompositionScript";
        desc.context = {0x534352495054ull, 1};
        desc.objects.names = &assets.names;
        auto made = UniquePtr<World>::TryMake(fixture.allocator, fixture.worldAllocator,
                                              fixture.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        fixture.world = Move(made.Value());
        component = fixture.AddMesh();
        return !component.IsNull() && SetMesh(HeroAsset) && ApplyMesh(HeroAsset) &&
               With([&](SkeletalMeshComponent& c) noexcept { return recorder.Attach(c); });
    }

    // function(C++ 이름)을 리플렉션으로 부르고 read에 넘긴다. 돌려주는 값은 함수의 오류다. 부르지
    // 못하면 시험이 실패한다.
    template <typename Read, typename... Args>
    ErrorCode Invoke(StringView function, Read&& read, const Args&... args) noexcept {
        auto found = fixture.types.FindFunctionByName(TypeIdOf<SkeletalMeshComponent>(), function);
        if (!found) {
            CHECK(found);
            return found.Error();
        }

        World& world = *fixture.world;
        FunctionCall call(fixture.allocator, Move(found.Value()));
        usize index = 0;
        const bool prepared =
            call.Prepare().IsOk() && (SetArgument(call, index++, args).IsOk() && ...);
        const bool called =
            prepared && call.Invoke(world.Objects(), world.Access(), component).IsOk();
        CHECK(prepared && called);
        if (called && call.FunctionError() == ErrorCode::None) {
            read(call);
        }

        return called ? call.FunctionError() : ErrorCode::InvalidArgument;
    }

    template <typename... Args>
    ErrorCode Run(StringView function, const Args&... args) noexcept {
        return Invoke(function, [](const FunctionCall&) noexcept {}, args...);
    }

    // 실패하면 null이고 lastError가 이유다.
    template <typename... Args>
    Handle Start(StringView function, const Args&... args) noexcept {
        Handle handle;
        lastError = Invoke(
            function,
            [&](const FunctionCall& call) noexcept {
                const Handle* result = call.ResultValue<Handle>();
                CHECK(result != nullptr);
                handle = result != nullptr ? *result : Handle{};
            },
            args...);
        return handle;
    }

    // slotGroup에 활성인 재생이다. 값이 없으면 null이다.
    Handle Active(StringView slotGroup) noexcept {
        Handle handle;
        (void)Invoke(
            "ScriptActiveAnimationComposition",
            [&](const FunctionCall& call) noexcept {
                const auto* result = call.ResultValue<Optional<Handle>>();
                CHECK(result != nullptr);
                if (result != nullptr && result->HasValue()) {
                    handle = **result;
                    CHECK(!handle.IsNull());
                }
            },
            slotGroup);
        return handle;
    }

    // 상태가 있으면 read에 넘기고 참이다.
    template <typename Read>
    bool Find(Handle handle, Read&& read) noexcept {
        bool hasValue = false;
        (void)Invoke(
            "ScriptFindAnimationComposition",
            [&](const FunctionCall& call) noexcept {
                const auto* result = call.ResultValue<Optional<ScriptStatus>>();
                CHECK(result != nullptr);
                if (result != nullptr && result->HasValue()) {
                    hasValue = true;
                    read(**result);
                }
            },
            handle);
        return hasValue;
    }

    bool HasStatus(Handle handle) noexcept {
        return Find(handle, [](const ScriptStatus&) noexcept {});
    }

    template <typename Asset>
    SoftObjectRef<Asset> Reference(uint64 id) noexcept {
        SoftObjectRef<Asset> reference(fixture.allocator);
        CHECK(id == 0 || reference.TryAssign(CompositionId(id), {}));
        return reference;
    }

    // 이벤트 step(0.3초)과 swing(0.5–0.7초)이 있는 1초짜리 단일 클립을 재생한다.
    bool PlayEventClip() noexcept {
        auto clip = mesh_fixture::MakeAnimatedClip(fixture.allocator, assets.skeleton, N("m0"),
                                                   N("step"), N("swing"));
        SoftObjectRef<AnimationAsset> reference(fixture.allocator);
        if (!clip || !reference.TryAssign(mesh_fixture::ClipAsset, {})) {
            return false;
        }

        // 방금 만든 사본이라 아직 아무도 읽지 않는다.
        for (ClipEvent& event : const_cast<AnimationClipShared&>(*clip).events) {
            event.type = N("Foot");
        }

        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.PlayAnimation(reference, true).IsOk() &&
                   c.ApplyLoadedClip(mesh_fixture::ClipAsset, clip).IsOk();
        });
    }

    ScriptRecorder scripts;

private:
    Result<void> SetArgument(FunctionCall& call, usize index, StringView text) noexcept {
        World& world = *fixture.world;
        FieldValue value(fixture.allocator);
        value.kind = ValueKind::Utf8String;
        if (auto assigned = value.string.TryAssign(text); !assigned) {
            return assigned;
        }

        return call.SetArgument(world.Objects(), world.Access(), index, value);
    }

    template <typename T>
    Result<void> SetArgument(FunctionCall& call, usize index, const T& value) noexcept {
        return call.SetArgumentValue(index, value);
    }
};

const Optional<float> NoTime{};

TEST(SkeletalMeshCompositionScript_Play) {
    ScriptRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()) && rig.Apply(Wave, rig.Make("Face")));
    const auto attack = rig.Reference<AnimationComposition>(Attack);
    const auto wave = rig.Reference<AnimationComposition>(Wave);
    // 빈 섹션 이름이면 첫 섹션이다.
    const Handle first = rig.Start("ScriptPlayAnimationComposition", attack, 1.0f, StringView{});
    REQUIRE(!first.IsNull());
    CHECK(rig.IsAt(first, "A", 0.0f) && rig.Status(first)->playRate == 1.0f);
    const Handle second =
        rig.Start("ScriptPlayAnimationComposition", attack, 2.0f, StringView("B"));
    REQUIRE(!second.IsNull());
    CHECK(rig.IsAt(second, "B", 1.0f) && rig.Status(second)->playRate == 2.0f);
    CHECK(rig.recorder.Has(Change(first, Kind::BlendingOut, true)));

    // stopOthersInGroup이 거짓이면 앞 재생이 남는다. blendInTime이 없으면 컴포지션의 값이다.
    const Handle third = rig.Start("ScriptPlayAnimationCompositionFrom", attack, 0.5f, 0.5f, false,
                                   Optional<float>(1.0f));
    REQUIRE(!third.IsNull());
    CHECK(rig.IsAt(third, "A", 0.5f) && rig.Status(third)->playRate == 0.5f &&
          rig.Status(third)->blendTime == 1.0f);
    CHECK(!rig.recorder.Has(Change(second, Kind::BlendingOut, true)));
    const Handle fourth =
        rig.Start("ScriptPlayAnimationCompositionFrom", wave, 1.0f, 0.0f, true, NoTime);
    REQUIRE(!fourth.IsNull());
    CHECK(rig.Status(fourth)->blendTime == BlendTime);
    CHECK(!rig.recorder.Has(Change(third, Kind::BlendingOut, true)));

    // 오류는 C++ 함수와 같다.
    AnimationCompositionPlayOptions options;
    options.startSection = rig.N("Nope");
    CHECK(rig.PlayError(Attack, options) != ErrorCode::None);
    const ErrorCode unknown = rig.lastError;
    CHECK(rig.Start("ScriptPlayAnimationComposition", attack, 1.0f, StringView("Nope")).IsNull() &&
          rig.lastError == unknown);
    CHECK(rig.Start("ScriptPlayAnimationComposition", rig.Reference<AnimationComposition>(0), 1.0f,
                    StringView{})
              .IsNull() &&
          rig.lastError == ErrorCode::InvalidArgument);
    CHECK(rig.Start("ScriptPlayAnimationComposition", attack, NAN, StringView{}).IsNull() &&
          rig.lastError == ErrorCode::InvalidArgument);
    CHECK(rig.Start("ScriptPlayAnimationCompositionFrom", attack, 1.0f, 0.0f, true,
                    Optional<float>(-1.0f))
              .IsNull() &&
          rig.lastError == ErrorCode::InvalidArgument);
}

TEST(SkeletalMeshCompositionScript_PlayClipInSlot) {
    ScriptRig rig;
    REQUIRE(rig.ready && rig.ApplyClip(Point, rig.Clip(2.0f, 30.0f)));
    const auto clip = rig.Reference<AnimationClip>(Point);
    ClipInSlotOptions options;
    options.blendIn.time = 0.5f;
    options.blendOut.time = 1.0f;
    options.playRate = 2.0f;
    options.loopCount = 2.5f;
    options.blendOutTriggerTime = 0.5f;
    options.startPosition = 1.0f;
    const Handle native = rig.PlayClip(Point, "Mouth", options);
    const Handle script = rig.Start("ScriptPlayClipInSlot", clip, StringView("DefaultSlot"), 0.5f,
                                    1.0f, 2.0f, 2.5f, 0.5f, 1.0f);
    REQUIRE(!native.IsNull() && !script.IsNull());
    // 5초 길이를 1초부터 2배로 재생하므로 1.5초 뒤에 블렌드 아웃한다. 그 앞뒤가 모두 같다.
    for (const double step : {0.0, 0.25, 1.0, 0.5}) {
        REQUIRE(rig.Tick(step));
        const auto expected = rig.Status(native);
        const auto status = rig.Status(script);
        REQUIRE(expected && status);
        CHECK(status->position == expected->position && status->weight == expected->weight &&
              status->phase == expected->phase && status->blendTime == expected->blendTime &&
              status->playRate == expected->playRate);
    }

    CHECK(rig.Status(script)->phase == AnimationCompositionBlendPhase::AutoOut &&
          rig.Status(script)->blendTime == 1.0f);
    CHECK(rig.Start("ScriptPlayClipInSlot", clip, StringView("Unknown"), 0.25f, 0.25f, 1.0f, 1.0f,
                    -1.0f, 0.0f)
              .IsNull() &&
          rig.lastError == ErrorCode::NotFound);
    CHECK(
        rig.Start("ScriptPlayClipInSlot", clip, StringView{}, 0.25f, 0.25f, 1.0f, 1.0f, -1.0f, 0.0f)
            .IsNull() &&
        rig.lastError == ErrorCode::InvalidArgument);
}

TEST(SkeletalMeshCompositionScript_Control) {
    ScriptRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()) && rig.Apply(Wave, rig.Make("Face")));
    const Handle attack = rig.Play(Attack);
    const Handle wave = rig.Play(Wave);
    REQUIRE(!attack.IsNull() && !wave.IsNull());
    const StringView a("A");
    const StringView b("B");
    CHECK(rig.Run("ScriptJumpToAnimationCompositionSection", attack, b) == ErrorCode::None);
    CHECK(rig.IsAt(attack, "B", 1.0f));
    // B 다음에 A로 돌아간다. 빈 이름은 연결을 끊는다.
    CHECK(rig.Run("ScriptSetNextAnimationCompositionSection", attack, b, a) == ErrorCode::None);
    REQUIRE(rig.Tick(1.25));
    CHECK(rig.IsAt(attack, "A", 0.25f));
    CHECK(rig.Run("ScriptSetNextAnimationCompositionSection", attack, a, StringView{}) ==
          ErrorCode::None);
    CHECK(rig.Run("SetAnimationCompositionPosition", attack, 0.5f, false) == ErrorCode::None);
    CHECK(rig.IsAt(attack, "A", 0.5f));
    CHECK(rig.Run("SetAnimationCompositionPlayRate", attack, 0.5f) == ErrorCode::None);
    CHECK(rig.Status(attack)->playRate == 0.5f);
    CHECK(rig.Run("SetAnimationCompositionPaused", attack, true) == ErrorCode::None);
    CHECK(rig.Status(attack)->paused);
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.IsAt(attack, "A", 0.5f));
    CHECK(rig.Run("ScriptJumpToAnimationCompositionSection", attack, StringView("Nope")) ==
          ErrorCode::NotFound);

    // 시간을 주면 그 시간으로, 주지 않으면 컴포지션의 값으로 블렌드 아웃한다.
    CHECK(rig.Run("ScriptStopAnimationComposition", attack, Optional<float>(0.5f)) ==
          ErrorCode::None);
    CHECK(rig.Status(attack)->blendTime == 0.5f);
    const Handle again = rig.Play(Attack);
    REQUIRE(!again.IsNull());
    CHECK(rig.Run("ScriptStopAnimationCompositionsInGroup", StringView("Body"), NoTime) ==
          ErrorCode::None);
    CHECK(rig.Status(again)->phase == AnimationCompositionBlendPhase::Stopped &&
          rig.Status(again)->blendTime == BlendTime);
    const Handle face = rig.Play(Wave);
    REQUIRE(!face.IsNull());
    CHECK(rig.Status(face)->phase == AnimationCompositionBlendPhase::In);
    CHECK(rig.Run("ScriptStopAllAnimationCompositions", Optional<float>(0.0f)) == ErrorCode::None);
    REQUIRE(rig.Tick(SmallStep));
    CHECK(!rig.Status(face));

    // 끝난 핸들의 오류는 C++ 함수와 같다.
    ErrorCode stale = ErrorCode::None;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        stale = ErrorOf(c.JumpToAnimationCompositionSection(face, rig.N("A")));
        return stale != ErrorCode::None;
    }));
    CHECK(rig.Run("ScriptJumpToAnimationCompositionSection", face, a) == stale);
    CHECK(rig.Run("ScriptSetNextAnimationCompositionSection", face, a, b) == stale);
    CHECK(rig.Run("ScriptStopAnimationComposition", face, NoTime) == stale);
    CHECK(rig.Run("SetAnimationCompositionPaused", face, true) == stale);
}

TEST(SkeletalMeshCompositionScript_Query) {
    ScriptRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()));
    CHECK(rig.Active("Body").IsNull() && !rig.HasStatus({}));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull() && rig.Tick(SmallStep));
    CHECK(rig.Active("Body") == handle && rig.Active("Face").IsNull());
    // 그룹을 고르지 않으면 어느 그룹의 것이든 찾는다.
    CHECK(rig.Active({}) == handle);
    CHECK(rig.Find(handle, [](const ScriptStatus& status) noexcept {
        CHECK(!status.loading && status.section.View() == StringView("A") &&
              status.position == 0.125f && status.playRate == 1.0f && !status.paused &&
              !status.reachedEnd && status.weight == 0.5f && !status.blendingOut);
    }));
    // 찾기만 하고 이름을 만들지 않는다.
    CHECK(rig.Active("NeverInterned").IsNull());
    CHECK(!rig.assets.names.TryFind("NeverInterned"));

    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationCompositionPaused(handle, true).IsOk() &&
               c.StopAnimationComposition(handle).IsOk();
    }));
    CHECK(rig.Find(handle, [](const ScriptStatus& status) noexcept {
        CHECK(status.paused && status.blendingOut);
    }));
    REQUIRE(rig.Tick(BlendTime));
    CHECK(!rig.HasStatus(handle) && rig.Active("Body").IsNull());
}

// 스크립트용 이벤트는 C++ 이벤트 바로 뒤에 같은 값과 이름의 글자를 넘긴다.
TEST(SkeletalMeshCompositionScript_Events) {
    ScriptRig rig;
    const MutableComposition data = rig.ready ? rig.Make() : MutableComposition{};
    REQUIRE(data && rig.AddEvent(data, "combo", 0.375f, 0.0f, true) &&
            rig.AddEvent(data, "trail", 0.5f, 0.75f, false));
    data->events[1].type = rig.N("Effect");
    REQUIRE(rig.Apply(Attack, data));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    for (uint32 tick = 0; tick < 16; ++tick) {
        REQUIRE(rig.Tick(SmallStep));
    }

    CHECK(rig.scripts.MatchesNative());
    CHECK(rig.scripts.Has(Change(handle, Kind::Started), {}));
    CHECK(rig.scripts.Has(Entered(handle, rig.N("B")), "B"));
    CHECK(rig.scripts.Has(Fired(handle, Phase::Triggered, rig.N("combo"), true), "combo"));
    CHECK(rig.scripts.Has(Fired(handle, Phase::Began, rig.N("trail")), "trail", "Effect"));
    CHECK(rig.scripts.Has(Fired(handle, Phase::Ended, rig.N("trail")), "trail", "Effect"));
    CHECK(rig.scripts.Has(Change(handle, Kind::Ended), {}));
}

// 단일 클립의 이벤트도 같은 이벤트로 온다.
TEST(SkeletalMeshCompositionScript_ClipEvents) {
    ScriptRig rig;
    REQUIRE(rig.ready && rig.PlayEventClip());
    // swing이 끝나는 0.7초를 지난 다음 프레임(1초)에 끝 이벤트가 온다.
    for (uint32 tick = 0; tick < 5; ++tick) {
        REQUIRE(rig.Tick(0.2));
    }

    CHECK(rig.scripts.MatchesNative());
    CHECK(rig.scripts.Has(Fired({}, Phase::Triggered, rig.N("step")), "step", "Foot"));
    CHECK(rig.scripts.Has(Fired({}, Phase::Began, rig.N("swing")), "swing", "Foot"));
    CHECK(rig.scripts.Has(Fired({}, Phase::Ended, rig.N("swing")), "swing", "Foot"));
}

// C++ 처리기가 컴포넌트를 파괴하면 그 이벤트는 스크립트에 오지 않는다. 끝나는 이벤트와 통지는 온다.
TEST(SkeletalMeshCompositionScript_NativeHandlerDestroys) {
    for (const bool usesClip : {false, true}) {
        ScriptRig rig;
        const MutableComposition data = rig.ready ? rig.Make() : MutableComposition{};
        REQUIRE(data && rig.AddEvent(data, "trail", 0.25f, 1.5f, false) &&
                rig.AddEvent(data, "step", 0.75f, 0.0f, false) && rig.Apply(Attack, data));
        const Handle handle = usesClip ? Handle{} : rig.Play(Attack);
        REQUIRE(usesClip ? rig.PlayEventClip() : !handle.IsNull());
        REQUIRE(rig.Tick(0.28));
        bool destroyed = false;
        REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.clipEvent
                .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                                  const SkeletalMeshClipEvent& event) noexcept {
                    if (event.name == rig.N("step")) {
                        destroyed = rig.fixture.world->DestroyComponent(rig.component).IsOk();
                    }
                })
                .IsOk();
        }));
        REQUIRE(rig.Tick(0.5));
        CHECK(destroyed);
        REQUIRE(rig.fixture.world->Tick(0.0));
        const Seen step = Fired(handle, Phase::Triggered, rig.N("step"));
        CHECK(rig.recorder.Has(step) && !rig.scripts.Has(step));
        if (!usesClip) {
            CHECK(rig.scripts.Has(Fired(handle, Phase::Ended, rig.N("trail")), "trail"));
            CHECK(rig.scripts.Has(Change(handle, Kind::Ended, true), {}));
        }

        CHECK(rig.scripts.ready && rig.scripts.followsNative);
    }
}

// 문자열을 할당하지 못하면 그 이벤트만 빠지고 Warning을 낸다. 빈 이름으로 오지 않는다.
TEST(SkeletalMeshCompositionScript_AllocationFailure) {
    // 한 프레임의 할당보다 넉넉히 큰 상한이다. 넘으면 시험이 실패한다.
    constexpr uint64 MaxAttempts = 64;
    uint32 dropped = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        Logs logs;
        ScriptRig rig;
        const MutableComposition data = rig.ready ? rig.Make() : MutableComposition{};
        REQUIRE(logs.ready && data);
        const Name longName = rig.N(LongName);
        data->sections[1].name = longName;
        data->sections[0].nextSection = longName;
        REQUIRE(rig.Apply(Attack, data));
        const Handle handle = rig.Play(Attack);
        REQUIRE(!handle.IsNull() && rig.Tick(0.75));
        const Seen entered = Entered(handle, longName);
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        const bool ticked = rig.Tick(0.5);
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        REQUIRE(ticked);
        const bool isDropped = rig.recorder.Has(entered) && !rig.scripts.Has(entered);
        dropped += isDropped ? 1 : 0;
        CHECK(rig.scripts.Has(entered) == rig.scripts.Has(entered, LongName));
        CHECK(logs.Pumped().notSent == (isDropped ? 1u : 0u));
        CHECK(!finished || rig.scripts.Has(entered, LongName));

        // 다음 통지는 다시 온다.
        REQUIRE(rig.Tick(1.0));
        CHECK(rig.scripts.Has(Change(handle, Kind::Ended), {}));
    }

    CHECK(finished && dropped > 0);
}

// 상태의 섹션 이름을 할당하지 못하면 값이 없다.
TEST(SkeletalMeshCompositionScript_StatusAllocationFailure) {
    Logs logs;
    ScriptRig rig;
    const MutableComposition data = rig.ready ? rig.Make() : MutableComposition{};
    REQUIRE(logs.ready && data);
    data->sections[0].name = rig.N(LongName);
    REQUIRE(rig.Apply(Attack, data));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    NFailAllocator& allocator = rig.fixture.worldAllocator;
    allocator.FailFromAttempt(1);
    const bool found = rig.HasStatus(handle);
    allocator.DisableFailure();
    CHECK(!found && logs.Pumped().notReturned == 1);
    CHECK(rig.Find(handle, [](const ScriptStatus& status) noexcept {
        CHECK(status.section.View() == LongName);
    }));
}

// 연결된 스크립트 처리기가 없으면 문자열을 만들지 않는다.
TEST(SkeletalMeshCompositionScript_UnboundEventsDoNotAllocate) {
    ClipRig rig;
    const MutableComposition data = rig.ready ? rig.Make() : MutableComposition{};
    REQUIRE(data);
    const Name longName = rig.N(LongName);
    data->sections[0].nextSection = longName;
    data->sections[1].name = longName;
    data->sections[1].nextSection = rig.N("A");
    REQUIRE(rig.Apply(Attack, data));
    const Handle handle = rig.Play(Attack);
    // 두 섹션을 한 바퀴 돌아 필요한 자리를 모두 잡는다.
    REQUIRE(!handle.IsNull() && rig.Tick(0.75) && rig.Tick(1.0) && rig.Tick(1.0));
    rig.recorder.Clear();
    const uint64 before = rig.fixture.worldAllocator.Attempts();
    REQUIRE(rig.Tick(1.0) && rig.Tick(1.0));
    CHECK(rig.recorder.Has(Entered(handle, longName)));
    CHECK(rig.fixture.worldAllocator.Attempts() == before);
}

// 이름 pool이 없는 World에서 이름이 필요한 함수는 Unsupported다. 이름이 비면 부를 수 있다.
TEST(SkeletalMeshCompositionScript_WithoutNames) {
    ScriptRig rig(false);
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()));
    const auto attack = rig.Reference<AnimationComposition>(Attack);
    CHECK(rig.Start("ScriptPlayAnimationComposition", attack, 1.0f, StringView("B")).IsNull() &&
          rig.lastError == ErrorCode::Unsupported);
    const Handle handle = rig.Start("ScriptPlayAnimationComposition", attack, 1.0f, StringView{});
    REQUIRE(!handle.IsNull());
    CHECK(rig.Run("ScriptJumpToAnimationCompositionSection", handle, StringView("B")) ==
          ErrorCode::Unsupported);
    CHECK(rig.Run("ScriptStopAnimationCompositionsInGroup", StringView("Body"), NoTime) ==
          ErrorCode::Unsupported);
    CHECK(rig.Active("Body").IsNull());
}

} // namespace skeletal_mesh_composition_script_tests_file
} // namespace rocks::test
