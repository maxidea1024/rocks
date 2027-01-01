#pragma once

// 편집 World가 레벨을 열고, 편집을 따라 navmesh를 짓는 시험의
// 토대다(Docs/Design/Navigation 15.8절). 형상이 오는 때는 시험이 정한다(NavLateComponent).
#include "NavStreamedLevelFixture.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::test::nav_editor_level_fixture {

using namespace nav_level_attach_fixture;
using namespace nav_streamed_level_fixture;
using nav_late::NavLateComponent;

// 막힌 자리를 남기는 상자의 반 크기(cm)다. 기본 agent가 오르지 못하는 높이다.
inline const Vec3d BlockHalf(150.0, 150.0, 150.0);
// 이웃 tile까지 넓은 상자의 반 크기(cm)다. 더 높으면 상자 속 바닥에 agent가 서므로 높이는 같다.
inline const Vec3d WideBlockHalf(300.0, 300.0, 150.0);
// 옮긴 자리다(cm). SouthWest와 다른 tile이다.
inline const Vec3d MovedTo(2500.0, -2500.0, 0.0);

// 저장한 레벨을 여는 것과 같은 편집 World 하나다. 주 Level에 바닥, 경계 volume, 늦게 오는 상자
// 둘이 있다.
struct EditorLevel {
    // scheduler가 있으면 tile을 worker에서 짓는다(EditorLevel보다 오래 산다).
    explicit EditorLevel(StringView layer = {}, WorkerScheduler* scheduler = nullptr) noexcept
        : fixture(layer, WorldKind::Editor, scheduler) {
        ready = fixture.ready && fixture.RegisterLateComponent();
    }

    // data를 넘기며 편입하고 build로 Actor를 놓은 뒤 편입을 마친다.
    template <class Build>
    bool Open(Span<const uint8> data, Build&& build) noexcept {
        level = fixture.AdoptMain(data);
        if (level.IsNull() || !build(*this)) {
            return false;
        }

        fixture.FinishAdoption(level);
        return true;
    }

    // at에 형상을 기다리는 상자를 놓는다. 컴포넌트다(실패면 빈 handle).
    ObjectHandle AddLate(const Vec3d& at, bool instanced = false) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = fixture.world->SpawnActor<Actor>(params);
        if (!actor) {
            return {};
        }

        auto added = fixture.world->AddComponentDeferred<NavLateComponent>(actor.Value());
        if (!added) {
            return {};
        }

        auto placed = fixture.world->With<NavLateComponent>(
            added.Value(), [&](NavLateComponent& late) noexcept {
                late.StartWaiting();
                if (instanced) {
                    late.UseInstances();
                }

                return late.SetRelativeLocation(at).IsOk() &&
                       late.SetCollisionProfileName(nav_test_geometry::BlockProfileName).IsOk();
            });
        return placed && placed.Value() && fixture.world->FinishAddingComponent(added.Value())
                   ? added.Value()
                   : ObjectHandle{};
    }

    // 바닥, 경계 volume, 기다리는 상자 둘이다.
    bool AddScene() noexcept {
        if (!fixture.AddWideFloor(level)) {
            return false;
        }

        first = AddLate(SouthWest);
        second = AddLate(NorthEast);
        return !first.IsNull() && !second.IsNull();
    }

    template <class Fn>
    bool Edit(ObjectHandle component, Fn&& edit) noexcept {
        return fixture.world->With<NavLateComponent>(component, Forward<Fn>(edit)).IsOk();
    }

    bool Arrive(ObjectHandle component, const Vec3d& half = BlockHalf) noexcept {
        return Edit(component, [&](NavLateComponent& late) noexcept { late.Arrive(half); });
    }

    bool MoveTo(ObjectHandle component, const Vec3d& to) noexcept {
        auto moved =
            fixture.world->With<NavLateComponent>(component, [&](NavLateComponent& late) noexcept {
                return late.SetRelativeLocation(to).IsOk();
            });
        return moved && moved.Value();
    }

    bool Destroy(ObjectHandle component) noexcept {
        auto owner = fixture.world->With<NavLateComponent>(
            component, [](const NavLateComponent& late) noexcept { return late.GetOwner(); });
        return owner && fixture.world->DestroyActor(owner.Value()).IsOk() &&
               fixture.TickAfterDestroy();
    }

    // 주 Level의 저장할 byte다(내보내지 못하면 빈 배열).
    Array<uint8> Exported(Span<const ObjectHandle> excluded = {}) noexcept {
        Array<uint8> bytes(NavigationAllocator());
        if (!Navigation().ExportLevelData(level, excluded, bytes)) {
            bytes.Clear();
        }

        return bytes;
    }

    ErrorCode ExportError() noexcept {
        Array<uint8> bytes(NavigationAllocator());
        const Result<uint32> exported = Navigation().ExportLevelData(level, {}, bytes);
        return exported ? ErrorCode::None : exported.Error();
    }

    // 다시 지은 것이 없고 레벨이 바뀐 것으로 보이지 않는지다.
    bool IsUntouched() noexcept {
        const NavigationBuildStatus status = Navigation().BuildStatus();
        return Navigation().BuildCount() == 0u && Navigation().TileRebuildCount() == 0u &&
               !status.IsOutdated() && status.remainingTiles == 0u;
    }

    // 지금 navmesh가 처음부터 지은 것과 같은지다. 끝나면 navmesh는 새로 지은 것이다.
    bool MatchesRebuild() noexcept {
        const Array<uint8> followed = Exported();
        return Navigation().Rebuild().IsOk() && SameBytes(followed, Exported());
    }

    NavigationWorldSubsystem& Navigation() noexcept {
        return fixture.Navigation();
    }

    AttachFixture fixture;
    ObjectHandle level;
    ObjectHandle first;
    ObjectHandle second;
    bool ready = false;
};

inline bool AddScene(EditorLevel& editor) noexcept {
    return editor.AddScene();
}

// build가 놓은 레벨을 다 지어 저장한 byte다(실패면 빈 배열). 늦게 오는 상자 둘은 이미 왔다.
template <class Build>
Array<uint8> SavedLevel(Build&& build, StringView layer = {}) noexcept {
    Array<uint8> none(NavigationAllocator());
    EditorLevel editor(layer);
    if (!editor.ready || !editor.Open({}, build)) {
        return none;
    }

    for (const ObjectHandle late : {editor.first, editor.second}) {
        if (!late.IsNull() && !editor.Arrive(late)) {
            return none;
        }
    }

    if (!editor.Navigation().Rebuild()) {
        return none;
    }

    return editor.Exported();
}

// 저장한 장면을 연다. 상자 둘은 아직 오지 않았다.
inline bool OpenScene(EditorLevel& editor, const Array<uint8>& stored) noexcept {
    return editor.ready && !stored.IsEmpty() && editor.Open(stored.View(), &AddScene) &&
           editor.fixture.Tick();
}

} // namespace rocks::test::nav_editor_level_fixture

#endif // ROCKS_WITH_EDITOR_DATA
