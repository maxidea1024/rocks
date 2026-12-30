#pragma once

#include "AnimationCompositionComponentTestSupport.h"
#include "SkinnedMeshTestSupport.h"

#include <Core/Move.h>
#include <WorldIntegration/Components/AnimationAttributeSettings.generated.h>
#include <WorldIntegration/Components/AnimationAttributeSettings.h>

// 컴포지션 컴포넌트 시험이 함께 쓰는 컴포넌트 하나와 재생 자료다(Docs/Design/AnimationComposition
// 11.2절). 재생 자료를 ApplyLoadedAnimationComposition으로 넣으므로 loader가 없다.
namespace rocks::test::composition_component_fixture {

namespace mesh_fixture = skinned_mesh_component_tests_file;

using mesh_fixture::ErrorOf;
using mesh_fixture::HeroAsset;
using mesh_fixture::SkeletonAsset;
using MutableComposition = SharedPtr<AnimationCompositionShared>;

constexpr float BlendTime = 0.25f;
constexpr float CompositionLength = 2.0f;
constexpr uint64 CompositionAssetHigh = 0x434f4d5000000000ull;

inline AssetId CompositionId(uint64 low) noexcept {
    return AssetId{Guid{CompositionAssetHigh, low}};
}

// 자주 쓰는 컴포지션 둘이다.
constexpr uint64 Attack = 1;
constexpr uint64 Wave = 2;

// HeroAsset 메시가 있는 컴포넌트 하나와 기록기다. World에 loader가 없다.
struct Rig {
    // readsSettings면 World가 settings의 프로젝트 설정을 읽는다. 그때는 rig보다 먼저 World를
    // 놓는다.
    explicit Rig(WorldKind kind = WorldKind::Game, bool readsSettings = false) noexcept
        : fixture(kind), settings(fixture), assets(fixture), recorder(fixture.allocator) {
        if (readsSettings && settings.ready) {
            settings.ready = settings.context->RegisterSettings<AnimationAttributeSettings>() &&
                             settings.context->Sync();
            fixture.MakeWorld(kind, settings.context.Get());
        }

        ready = fixture.registered && settings.ready && assets.ready && fixture.world &&
                fixture.world->Initialize().IsOk();
        if (!ready) {
            return;
        }

        component = fixture.AddMesh();
        ready = !component.IsNull() && SetMesh(HeroAsset) && ApplyMesh(HeroAsset) &&
                With([&](SkeletalMeshComponent& c) noexcept { return recorder.Attach(c); });
    }

    template <typename Body>
    bool With(Body&& body) noexcept {
        bool passed = false;
        const auto entered = fixture.world->With<SkeletalMeshComponent>(
            component, [&](SkeletalMeshComponent& c) noexcept { passed = body(c); });
        return entered.IsOk() && passed;
    }

    bool SetMesh(AssetId asset) noexcept {
        SoftObjectRef<SkinnedAsset> reference(fixture.allocator);
        return (asset.IsNull() || reference.TryAssign(asset, {}).IsOk()) &&
               With([&](SkeletalMeshComponent& c) noexcept {
                   return c.SetSkinnedAsset(reference).IsOk();
               });
    }

    // asset의 새 사본을 넣는다.
    bool ApplyMesh(AssetId asset) noexcept {
        auto mesh = assets.ReadWithLods(fixture.allocator, 1, 0, SkeletonAsset);
        return mesh && With([&](SkeletalMeshComponent& c) noexcept {
                   return c.ApplyLoadedSkinnedMesh(asset, mesh).IsOk();
               });
    }

    Name N(StringView text) noexcept {
        return assets.Intern(text);
    }

    // 섹션 A [0, 1) → B [1, 2], 블렌드는 앞뒤 모두 0.25초 Linear다. 클립은 없다.
    MutableComposition Make(StringView group = "Body") noexcept {
        auto made = MutableComposition::TryMake(fixture.allocator, fixture.allocator);
        if (!made) {
            return {};
        }

        AnimationCompositionShared& data = *made.Value();
        data.skeleton = SkeletonAsset;
        data.slotGroup = N(group);
        data.length = CompositionLength;
        data.blendIn.time = BlendTime;
        data.blendIn.easing = BlendEasing::Linear;
        data.blendOut.time = BlendTime;
        data.blendOut.easing = BlendEasing::Linear;
        AnimationCompositionSection first;
        first.name = N("A");
        first.nextSection = N("B");
        AnimationCompositionSection second;
        second.name = N("B");
        second.startTime = 1.0f;
        const bool filled = data.sections.TryPushBack(first) && data.sections.TryPushBack(second);
        return filled ? Move(made.Value()) : MutableComposition{};
    }

    bool AddEvent(const MutableComposition& data, StringView name, float time, float duration,
                  bool immediate) noexcept {
        ClipEvent event;
        event.name = N(name);
        event.time = time;
        event.duration = duration;
        event.immediate = immediate;
        return data->events.TryPushBack(Move(event)).IsOk();
    }

    ErrorCode ApplyError(uint64 id, const MutableComposition& data) noexcept {
        ErrorCode error = ErrorCode::None;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.ApplyLoadedAnimationComposition(CompositionId(id), data));
            return true;
        });
        return error;
    }

    bool Apply(uint64 id, const MutableComposition& data) noexcept {
        return data && ApplyError(id, data) == ErrorCode::None;
    }

    // 실패하면 null이고 lastError가 이유다.
    Handle Play(uint64 id, const AnimationCompositionPlayOptions& options = {}) noexcept {
        SoftObjectRef<AnimationComposition> reference(fixture.allocator);
        Handle handle;
        lastError = ErrorCode::OutOfMemory;
        if (!reference.TryAssign(CompositionId(id), {})) {
            return handle;
        }

        (void)With([&](SkeletalMeshComponent& c) noexcept {
            auto played = c.PlayAnimationComposition(reference, options);
            lastError = ErrorOf(played);
            handle = played ? played.Value() : Handle{};
            return true;
        });
        return handle;
    }

    ErrorCode PlayError(uint64 id, const AnimationCompositionPlayOptions& options = {}) noexcept {
        (void)Play(id, options);
        return lastError;
    }

    bool Tick(double delta) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            TickContext context;
            context.deltaSeconds = delta;
            context.frameIndex = ++frame;
            c.OnTick(context);
            return true;
        });
    }

    Optional<AnimationCompositionStatus> Status(Handle handle) noexcept {
        Optional<AnimationCompositionStatus> status;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            status = c.FindAnimationComposition(handle);
            return true;
        });
        return status;
    }

    bool IsAt(Handle handle, StringView section, float position) noexcept {
        const auto status = Status(handle);
        return status && !status->loading && status->section == N(section) &&
               status->position == position;
    }

    mesh_fixture::Fixture fixture;
    mesh_fixture::SettingsFixture settings;
    mesh_fixture::SkinnedAssets assets;
    Recorder recorder;
    ObjectHandle component{};
    uint64 frame = 0;
    ErrorCode lastError = ErrorCode::None;
    bool ready = false;
};

} // namespace rocks::test::composition_component_fixture
