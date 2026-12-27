#pragma once

#include "AnimationCompositionComponentRig.h"

#include <Core/Text/NamePool.h>
#include <Object/FunctionCall.h>
#include <Object/TypeRegistry.h>

// 스켈레탈 메시 컴포넌트의 스크립트용 함수를 Sparks 호스트처럼 리플렉션으로 부르는
// 도우미다(Docs/Design/AnimationComposition 11.2절, Docs/Design/AnimationGraph 20.6절).
namespace rocks::test::mesh_script_fixture {

namespace mesh_fixture = skinned_mesh_component_tests_file;

using mesh_fixture::HeroAsset;

inline Result<void> SetScriptArgument(mesh_fixture::Fixture& fixture, FunctionCall& call,
                                      usize index, StringView text) noexcept {
    World& world = *fixture.world;
    FieldValue value(fixture.allocator);
    value.kind = ValueKind::Utf8String;
    if (auto assigned = value.string.TryAssign(text); !assigned) {
        return assigned;
    }

    return call.SetArgument(world.Objects(), world.Access(), index, value);
}

template <typename T>
Result<void> SetScriptArgument(mesh_fixture::Fixture&, FunctionCall& call, usize index,
                               const T& value) noexcept {
    return call.SetArgumentValue(index, value);
}

// function(C++ 이름)을 부르고, 함수가 성공하면 read에 넘긴다. 돌려주는 값은 함수의 오류다. 부르지
// 못하면 시험이 실패한다. 문자열은 StringView로 준다.
template <typename Read, typename... Args>
ErrorCode InvokeScript(mesh_fixture::Fixture& fixture, ObjectHandle component, StringView function,
                       Read&& read, const Args&... args) noexcept {
    auto found = fixture.types.FindFunctionByName(TypeIdOf<SkeletalMeshComponent>(), function);
    if (!found) {
        CHECK(found);
        return found.Error();
    }

    World& world = *fixture.world;
    FunctionCall call(fixture.allocator, Move(found.Value()));
    usize index = 0;
    const bool prepared =
        call.Prepare().IsOk() && (SetScriptArgument(fixture, call, index++, args).IsOk() && ...);
    const bool called = prepared && call.Invoke(world.Objects(), world.Access(), component).IsOk();
    CHECK(prepared && called);
    if (called && call.FunctionError() == ErrorCode::None) {
        read(call);
    }

    return called ? call.FunctionError() : ErrorCode::InvalidArgument;
}

// rig의 World를 에셋과 같은 이름 pool을 쓰는 것으로 바꾸고 메시 컴포넌트를 다시 만든다. 기본 Rig의
// World에는 이름 pool이 없다. pool이 World보다 먼저 사라지지 않게 rig의 소멸자에서 World를 비운다.
inline bool UseWorldWithNames(composition_component_fixture::Rig& rig) noexcept {
    mesh_fixture::Fixture& fixture = rig.fixture;
    fixture.world.Reset();
    WorldDesc desc;
    desc.name = "MeshScript";
    desc.context = {0x534352495054ull, 1};
    desc.objects.names = &rig.assets.names;
    auto made =
        UniquePtr<World>::TryMake(fixture.allocator, fixture.worldAllocator, fixture.types, desc);
    if (!made || !made.Value()->Initialize()) {
        return false;
    }

    fixture.world = Move(made.Value());
    rig.component = fixture.AddMesh();
    return !rig.component.IsNull() && rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset) &&
           rig.With([&](SkeletalMeshComponent& c) noexcept { return rig.recorder.Attach(c); });
}

} // namespace rocks::test::mesh_script_fixture
