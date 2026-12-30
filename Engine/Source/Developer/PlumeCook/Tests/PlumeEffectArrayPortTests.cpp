#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookLoadRig.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <EnginePlume/EffectArrayPorts.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeSystemInstance.h>

// PU8f2 효과 컴포넌트 배열 포트 API 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.13-Pu8f2ArrayPorts.ko.md 9.13.6·9.13.9절). 쿠킹한 시스템(User.Px 배열 포트 — 입자 갱신이
// Get(0)·Length를 읽음)을 컴포넌트로 돌리고 SetEffectArray·SetEffectArrayValue·GetEffectArray·
// Position·Matrix 함수를 부른다. 설정은 override 사본을 만들고 도는 인스턴스의 그 근원만 다시
// 만든다(시뮬레이션은 이어 간다).
namespace rocks::plume_effect_array_port_test {

using namespace rocks::plume_system_cook_load_test;

namespace {

constexpr StringView ArrayName = "Px";
constexpr StringView MissingName = "Missing";
// 어느 스크립트도 읽지 않는 배열 선언이다(User 근원이 아니다 — NotFound).
constexpr StringView UnusedName = "Unused";
constexpr StringView ObjectName = "Thing";
constexpr StringView OverrideCopyName = "UserPort_0";
constexpr StringView EditorWarning = "Plume array port {Name} cannot be set in an editor world";
constexpr float SetValues[] = {9.0f, 1.0f};
constexpr usize SetCount = sizeof(SetValues) / sizeof(SetValues[0]);
constexpr float ElementValue = 5.0f;
constexpr float GrownValue = 7.0f;
constexpr int32 GrowGap = 2;
constexpr int32 FarIndex = 10;
// LWC 시험 자리: 타일 (3, −2, 0) 안의 점이다(시뮬레이션 좌표가 float로 정확한 값).
constexpr double TileSize = static_cast<double>(PlumeLwcTileSize);
constexpr double TileX = 3.0;
constexpr double TileY = -2.0;
constexpr Vec3d EffectLocation = Vec3d(TileX * TileSize, TileY* TileSize, 0.0);
constexpr Vec3d LocalOffsets[] = {Vec3d(1234.5, -10.0, 50.0), Vec3d(-0.25, 8.0, -4096.0)};
constexpr usize PointCount = sizeof(LocalOffsets) / sizeof(LocalOffsets[0]);
constexpr usize MatrixValues = 16;
constexpr usize MatrixTranslation = 12;
// 4열이 (0,0,0,1)이 아닌 행렬 칸이다(row-major m[row*4+col] — 3·7·11은 4열).
constexpr usize ProjectiveCell = 3;
constexpr double ProjectiveValue = 0.5;

void Settle(CookLoadRig& rig) noexcept {
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
}

// 컴포넌트의 지금 배열(9.13.6절 읽기 차례)이다.
Array<float> Current(CookLoadRig& rig, ObjectHandle component) noexcept {
    Array<float> values(rig.allocator);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(GetEffectArray(effect, ArrayName, values).IsOk());
    });
    return values;
}

bool Same(const Array<float>& values, std::initializer_list<float> expected) noexcept {
    if (values.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const float value : expected) {
        if (values[index++] != value) {
            return false;
        }
    }

    return true;
}

bool SameArrays(const Array<float>& left, const Array<float>& right) noexcept {
    return left == right;
}

// override 사본(UserPort_0)이 있는가다.
bool HasOverride(CookLoadRig& rig, ObjectHandle component) noexcept {
    bool found = false;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        found = static_cast<bool>(
            rig.world->Objects().FindChild(rig.world->Access(), effect.Handle(), OverrideCopyName));
    });
    return found;
}

// override 사본 객체의 Float 값이다(없으면 빈 배열).
Array<float> OverrideValues(CookLoadRig& rig, ObjectHandle component) noexcept {
    Array<float> values(rig.allocator);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto child =
            rig.world->Objects().FindChild(rig.world->Access(), effect.Handle(), OverrideCopyName);
        if (!child) {
            return;
        }

        rig.EditPort<FloatArrayPort>(child.Value(), [&](FloatArrayPort& port) noexcept {
            REQUIRE(values.TryAppend(port.values.View()).IsOk());
        });
    });
    return values;
}

int32 Particles(CookLoadRig& rig, ObjectHandle component) noexcept {
    int32 count = -1;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        if (const PlumeSystemInstance* instance = effect.Instance()) {
            count = instance->Emitter(0).NumParticles();
        }
    });
    return count;
}

float AgeOf(CookLoadRig& rig, ObjectHandle component) noexcept {
    float age = -1.0f;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        if (const PlumeSystemInstance* instance = effect.Instance()) {
            age = instance->Age();
        }
    });
    return age;
}

} // namespace

// 설정 → 다음 tick 입자 스크립트가 새 값을 읽는다(시뮬레이션은 이어 간다 — 입자 수·나이).
TEST(EffectArrayPorts_SetReachesParticles) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, true) && rig.StartWorld());
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadArrayPortLow));
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    CHECK(Same(Current(rig, component),
               {LoadArrayDefaults[0], LoadArrayDefaults[1], LoadArrayDefaults[2]}));
    const int32 before = Particles(rig, component);
    REQUIRE(before > 0);
    CHECK(FloatRows(rig, component, "Particles.PortUser", LoadArrayDefaults[0]) > 0);
    CHECK(IntRows(rig, component, "Particles.PortLength", 3) > 0);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(GetEffectArrayValue<float>(effect, ArrayName, 1).Value() == LoadArrayDefaults[1]);
        CHECK(GetEffectArrayValue<float>(effect, ArrayName, 3).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(GetEffectArrayValue<float>(effect, ArrayName, -1).Error() ==
              ErrorCode::InvalidArgument);
    });
    CHECK(!HasOverride(rig, component));

    const float age = AgeOf(rig, component);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(SetEffectArray<float>(effect, ArrayName, Span<const float>(SetValues)).IsOk());
    });
    CHECK(HasOverride(rig, component));
    CHECK(Particles(rig, component) == before);
    REQUIRE(rig.Tick());
    // 앞서 있던 입자는 모두 이번 갱신에서 새 배열을 읽었다(새 입자는 그 프레임 갱신을 건너뛴다).
    CHECK(Particles(rig, component) == before + LoadArraySpawnCount);
    CHECK(FloatRows(rig, component, "Particles.PortUser", SetValues[0]) == before);
    CHECK(IntRows(rig, component, "Particles.PortLength", 2) == before);
    CHECK(AgeOf(rig, component) > age);
    CHECK(Same(Current(rig, component), {SetValues[0], SetValues[1]}));
    CHECK(Same(OverrideValues(rig, component), {SetValues[0], SetValues[1]}));
}

// 원소 설정은 스크립트 수정 사본을 옮긴다(override가 없을 때도). sizeToFit 늘이기, 실패한 설정은
// 아무것도 바꾸지 않는다.
TEST(EffectArrayPorts_ElementKeepsScriptChanges) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, true) && rig.StartWorld());
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadArrayWriteLow));
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    // 이미터 갱신이 프레임마다 Add(0)한다.
    const Array<float> written = Current(rig, component);
    const usize length = written.Size();
    REQUIRE(length > 3);
    CHECK(written[length - 1] == 0.0f);
    CHECK(!HasOverride(rig, component));

    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(SetEffectArrayValue<float>(effect, ArrayName, 0, ElementValue, false).IsOk());
    });
    Array<float> expected(rig.allocator);
    REQUIRE(expected.TryAppend(written.View()).IsOk());
    expected[0] = ElementValue;
    CHECK(SameArrays(Current(rig, component), expected));
    CHECK(SameArrays(OverrideValues(rig, component), expected));
    // 스크립트는 바뀐 배열에 이어 쓴다.
    REQUIRE(rig.Tick());
    CHECK(Current(rig, component).Size() == length + 1);

    // sizeToFit: 끝 너머 자리까지 기본값(0)으로 늘인다.
    const int32 grownIndex = static_cast<int32>(length + 1) + GrowGap;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(SetEffectArrayValue<float>(effect, ArrayName, grownIndex, GrownValue, true).IsOk());
    });
    const Array<float> grown = Current(rig, component);
    REQUIRE(grown.Size() == static_cast<usize>(grownIndex) + 1);
    CHECK(grown[static_cast<usize>(grownIndex)] == GrownValue);
    CHECK(grown[static_cast<usize>(grownIndex) - 1] == 0.0f);
    CHECK(grown[0] == ElementValue);

    // 실패한 설정(범위 밖·음수·INT32_MAX·틀린 T)은 인스턴스 수정 사본·override 객체를 바꾸지
    // 않는다. tick 한 번으로 이미터 Add가 수정 사본을 만든 상태에서 본다.
    REQUIRE(rig.Tick());
    const Array<float> modified = Current(rig, component);
    REQUIRE(modified.Size() == grown.Size() + 1);
    const Array<float> objectBefore = OverrideValues(rig, component);
    CHECK(SameArrays(objectBefore, grown));
    // 끝 너머 첫 자리다(이미터 Add로 수정 사본이 grown보다 하나 길다).
    const int32 pastEnd = static_cast<int32>(modified.Size());
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(SetEffectArrayValue<float>(effect, ArrayName, pastEnd, GrownValue, false).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(SetEffectArrayValue<float>(effect, ArrayName, -1, GrownValue, true).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(SetEffectArrayValue<float>(effect, ArrayName, NumericLimits<int32>::Max(), GrownValue,
                                         true)
                  .Error() == ErrorCode::InvalidArgument);
        const int32 ints[] = {1};
        CHECK(SetEffectArray<int32>(effect, ArrayName, Span<const int32>(ints)).Error() ==
              ErrorCode::TypeMismatch);
    });
    CHECK(SameArrays(Current(rig, component), modified));
    CHECK(SameArrays(OverrideValues(rig, component), objectBefore));

    // override가 없는 컴포넌트에서 sizeToFit 거짓 범위 밖은 override를 만들지 않는다.
    const ObjectHandle fresh = rig.Spawn(SystemCookId(LoadArrayPortLow));
    Settle(rig);
    REQUIRE(rig.IsActive(fresh));
    rig.On(fresh, [&](EffectComponent& effect) noexcept {
        CHECK(SetEffectArrayValue<float>(effect, ArrayName, FarIndex, GrownValue, false).Error() ==
              ErrorCode::InvalidArgument);
        const int32 ints[] = {1};
        CHECK(SetEffectArray<int32>(effect, ArrayName, Span<const int32>(ints)).Error() ==
              ErrorCode::TypeMismatch);
    });
    CHECK(!HasOverride(rig, fresh));
}

// 읽기 세 근원(도는 인스턴스·override·기본 실행 객체)과 오류.
TEST(EffectArrayPorts_ReadSourcesAndErrors) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(true, false, true) && rig.StartWorld());
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadArrayWriteLow));
    // 준비 전에는 실행 설정이 없다(InvalidArgument).
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(SetEffectArray<float>(effect, ArrayName, Span<const float>(SetValues)).Error() ==
              ErrorCode::InvalidArgument);
        Array<float> values(rig.allocator);
        CHECK(GetEffectArray(effect, ArrayName, values).Error() == ErrorCode::InvalidArgument);
    });
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(SetEffectArray<float>(effect, ArrayName, Span<const float>(SetValues)).IsOk());
    });
    REQUIRE(rig.Tick());
    // 인스턴스: override 값 뒤에 스크립트가 더한 원소가 있다.
    CHECK(Current(rig, component).Size() == SetCount + 1);
    // 인스턴스가 끝나면 지금 표의 실행 객체(override)다.
    rig.On(component, [&](EffectComponent& effect) noexcept { effect.DeactivateImmediate(); });
    CHECK(Same(Current(rig, component), {SetValues[0], SetValues[1]}));
    // override가 없으면 시스템 기본 실행 객체다.
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ClearUserPortOverride(ArrayName).IsOk());
    });
    CHECK(Same(Current(rig, component),
               {LoadArrayDefaults[0], LoadArrayDefaults[1], LoadArrayDefaults[2]}));

    // 활성하지 않은 컴포넌트(인스턴스 없음)도 기본 실행 객체를 읽는다.
    const ObjectHandle idle =
        rig.SpawnWith(SystemCookId(LoadArrayPortLow), StringView(),
                      [](EffectComponent& effect) noexcept { effect.autoActivate = false; });
    Settle(rig);
    CHECK(!rig.IsActive(idle));
    CHECK(Same(Current(rig, idle),
               {LoadArrayDefaults[0], LoadArrayDefaults[1], LoadArrayDefaults[2]}));

    // 오류: 없는 이름·스크립트가 쓰지 않는 선언 NotFound, 틀린 T TypeMismatch, 배열이 아닌
    // 포트·Object 선언 TypeMismatch.
    rig.On(idle, [&](EffectComponent& effect) noexcept {
        Array<float> values(rig.allocator);
        CHECK(GetEffectArray(effect, MissingName, values).Error() == ErrorCode::NotFound);
        CHECK(SetEffectArray<float>(effect, MissingName, Span<const float>(SetValues)).Error() ==
              ErrorCode::NotFound);
        CHECK(GetEffectArray(effect, UnusedName, values).Error() == ErrorCode::NotFound);
        CHECK(SetEffectArray<float>(effect, UnusedName, Span<const float>(SetValues)).Error() ==
              ErrorCode::NotFound);
        Array<int32> ints(rig.allocator);
        CHECK(GetEffectArray(effect, ArrayName, ints).Error() == ErrorCode::TypeMismatch);
    });
    const ObjectHandle fixture = rig.Spawn(SystemCookId(LoadPortLow));
    const ObjectHandle objects = rig.Spawn(SystemCookId(LoadObjectLow));
    Settle(rig);
    rig.On(fixture, [&](EffectComponent& effect) noexcept {
        CHECK(SetEffectArray<float>(effect, ArrayName, Span<const float>(SetValues)).Error() ==
              ErrorCode::TypeMismatch);
    });
    rig.On(objects, [&](EffectComponent& effect) noexcept {
        Array<float> values(rig.allocator);
        CHECK(GetEffectArray(effect, ObjectName, values).Error() == ErrorCode::TypeMismatch);
    });
}

// 새 판 통지 뒤 다시 활성 전(옛 실행 설정의 인스턴스가 돌 때)에는 CurrentInstance가 없어 지금
// 실행 설정 쪽(override·기본 실행 객체)을 읽는다(9.13.6절). 옛 인스턴스의 수정 사본은 읽지 않고,
// 설정은 override만 바꾸며 옛 인스턴스는 그대로 돈다. 다시 활성하면 새 인스턴스가 override를 쓴다.
TEST(EffectArrayPorts_StaleInstanceReadsCurrentData) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, true) && rig.StartWorld());
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadArrayWriteLow));
    const ObjectHandle donor = rig.Spawn(SystemCookId(LoadArrayPortLow));
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    // 이미터 갱신이 프레임마다 Add(0)해서 인스턴스 배열이 기본값보다 길다.
    const Array<float> written = Current(rig, component);
    REQUIRE(written.Size() > 3);

    // 같은 이름 선언을 가진 다른 실행 설정을 새 판처럼 넣는다(ApplyLoadedSystem — 준비 통지 길).
    SharedPtr<const PlumeSystemRuntimeData> next;
    rig.On(donor, [&](EffectComponent& effect) noexcept { next = effect.SystemData(); });
    REQUIRE(static_cast<bool>(next));
    const PlumeSystemInstance* stale = nullptr;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SystemData().Get() != next.Get());
        REQUIRE(effect.ApplyLoadedSystem(SystemCookId(LoadArrayWriteLow), next).IsOk());
        stale = effect.Instance();
    });
    REQUIRE(stale != nullptr);
    CHECK(Same(Current(rig, component),
               {LoadArrayDefaults[0], LoadArrayDefaults[1], LoadArrayDefaults[2]}));

    // 설정은 override만 바꾼다(옛 인스턴스의 테이블은 그대로 — 계속 Add한다).
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(SetEffectArray<float>(effect, ArrayName, Span<const float>(SetValues)).IsOk());
        CHECK(effect.Instance() == stale);
    });
    CHECK(Same(Current(rig, component), {SetValues[0], SetValues[1]}));
    CHECK(Same(OverrideValues(rig, component), {SetValues[0], SetValues[1]}));
    REQUIRE(rig.Tick());
    CHECK(Same(Current(rig, component), {SetValues[0], SetValues[1]}));

    // 다시 활성하면 새 실행 설정의 인스턴스가 override를 읽는다(새 설정은 Add하지 않는다).
    rig.On(component, [&](EffectComponent& effect) noexcept { effect.ResetSystem(); });
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    CHECK(Same(Current(rig, component), {SetValues[0], SetValues[1]}));
    CHECK(FloatRows(rig, component, "Particles.PortUser", SetValues[0]) > 0);
}

// 편집 World에서 설정은 WrongContext이고 부를 때마다 Warning 한 줄이다.
TEST(EffectArrayPorts_EditorWorldRejectsSet) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, true) && rig.StartWorld(WorldKind::Editor));
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadArrayPortLow));
    REQUIRE(rig.Settle());
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(SetEffectArray<float>(effect, ArrayName, Span<const float>(SetValues)).Error() ==
              ErrorCode::WrongContext);
        CHECK(SetEffectArrayValue<float>(effect, ArrayName, 0, ElementValue, true).Error() ==
              ErrorCode::WrongContext);
    });
    CHECK(logs.CountWith(LogLevel::Warning, EditorWarning, "Name=Px;") == 2);
    CHECK(!HasOverride(rig, component));
}

// Position: LWC tile이 있는 인스턴스에서 세계 ↔ 시뮬레이션 왕복, 인스턴스가 없으면 원점 0.
TEST(EffectArrayPorts_PositionLwc) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, true) && rig.StartWorld());
    const ObjectHandle component = rig.SpawnWith(
        SystemCookId(LoadArrayPositionLow), StringView(), [](EffectComponent& effect) noexcept {
            REQUIRE(effect.SetRelativeLocation(EffectLocation).IsOk());
        });
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.Instance() != nullptr);
        CHECK(effect.Instance()->LwcTile() ==
              Vec3(static_cast<float>(TileX), static_cast<float>(TileY), 0.0f));
        Vec3d world[PointCount];
        for (usize index = 0; index < PointCount; ++index) {
            world[index] = EffectLocation + LocalOffsets[index];
        }

        REQUIRE(SetEffectArrayPositions(effect, ArrayName, Span<const Vec3d>(world)).IsOk());
        Array<Vec3d> back(rig.allocator);
        REQUIRE(GetEffectArrayPositions(effect, ArrayName, back).IsOk());
        REQUIRE(back.Size() == PointCount);
        for (usize index = 0; index < PointCount; ++index) {
            CHECK(back[index] == world[index]);
        }

        const Vec3d extra = EffectLocation + LocalOffsets[0];
        REQUIRE(SetEffectArrayPositionValue(effect, ArrayName, 3, extra, true).IsOk());
        CHECK(GetEffectArrayPositionValue(effect, ArrayName, 3).Value() == extra);
        CHECK(GetEffectArrayPositionValue(effect, ArrayName, 2).Value() == EffectLocation);
    });

    // override 객체에는 시뮬레이션 좌표(세계 − 타일 원점)가 들었다.
    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto child =
            rig.world->Objects().FindChild(rig.world->Access(), effect.Handle(), OverrideCopyName);
        REQUIRE(child);
        rig.EditPort<PositionArrayPort>(child.Value(), [&](PositionArrayPort& port) noexcept {
            REQUIRE(port.values.Size() == PointCount + 2);
            CHECK(port.values[0] == Vec3(static_cast<float>(LocalOffsets[0].x),
                                         static_cast<float>(LocalOffsets[0].y),
                                         static_cast<float>(LocalOffsets[0].z)));
        });
    });

    // 인스턴스가 없으면 원점 0이다.
    const ObjectHandle idle = rig.SpawnWith(
        SystemCookId(LoadArrayPositionLow), StringView(), [](EffectComponent& effect) noexcept {
            effect.autoActivate = false;
            REQUIRE(effect.SetRelativeLocation(EffectLocation).IsOk());
        });
    Settle(rig);
    rig.On(idle, [&](EffectComponent& effect) noexcept {
        const Vec3d point = LocalOffsets[0];
        REQUIRE(SetEffectArrayPositionValue(effect, ArrayName, 0, point, true).IsOk());
        CHECK(GetEffectArrayPositionValue(effect, ArrayName, 0).Value() == point);
    });
}

// Matrix: applyLwcRebase면 번역 행(m[12..14])만 타일 원점으로 옮기고, 4열이 (0,0,0,1)이 아닌 칸도
// 그대로 왕복한다. 끄면 그대로 float로 바꾼다.
TEST(EffectArrayPorts_MatrixRebase) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, true) && rig.StartWorld());
    const ObjectHandle component = rig.SpawnWith(
        SystemCookId(LoadArrayMatrixLow), StringView(), [](EffectComponent& effect) noexcept {
            REQUIRE(effect.SetRelativeLocation(EffectLocation).IsOk());
        });
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    Mat4d matrix = Mat4d::Identity();
    for (usize cell = 0; cell < MatrixValues; ++cell) {
        matrix.m[cell] = static_cast<double>(cell) + 1.0;
    }

    matrix.m[ProjectiveCell] = ProjectiveValue;
    matrix.m[MatrixTranslation + 0] = EffectLocation.x + LocalOffsets[0].x;
    matrix.m[MatrixTranslation + 1] = EffectLocation.y + LocalOffsets[0].y;
    matrix.m[MatrixTranslation + 2] = EffectLocation.z + LocalOffsets[0].z;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        const Mat4d matrices[] = {matrix};
        REQUIRE(
            SetEffectArrayMatrices(effect, ArrayName, Span<const Mat4d>(matrices), true).IsOk());
        auto back = GetEffectArrayMatrixValue(effect, ArrayName, 0, true);
        REQUIRE(back.IsOk());
        for (usize cell = 0; cell < MatrixValues; ++cell) {
            CHECK(back.Value().m[cell] == matrix.m[cell]);
        }
    });
    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto child =
            rig.world->Objects().FindChild(rig.world->Access(), effect.Handle(), OverrideCopyName);
        REQUIRE(child);
        rig.EditPort<MatrixArrayPort>(child.Value(), [&](MatrixArrayPort& port) noexcept {
            REQUIRE(port.values.Size() == 1);
            const Mat4& stored = port.values[0];
            CHECK(stored.m[MatrixTranslation + 0] == static_cast<float>(LocalOffsets[0].x));
            CHECK(stored.m[MatrixTranslation + 1] == static_cast<float>(LocalOffsets[0].y));
            CHECK(stored.m[MatrixTranslation + 2] == static_cast<float>(LocalOffsets[0].z));
            CHECK(stored.m[ProjectiveCell] == static_cast<float>(ProjectiveValue));
            CHECK(stored.m[MatrixTranslation + 3] == static_cast<float>(matrix.m[15]));
        });
    });

    // rebase를 끄면 번역도 그대로 저장하고 그대로 읽는다. 켜고 읽으면 원점이 더해진다.
    Mat4d plain = matrix;
    plain.m[MatrixTranslation + 0] = LocalOffsets[1].x;
    plain.m[MatrixTranslation + 1] = LocalOffsets[1].y;
    plain.m[MatrixTranslation + 2] = LocalOffsets[1].z;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        const Mat4d matrices[] = {plain};
        REQUIRE(
            SetEffectArrayMatrices(effect, ArrayName, Span<const Mat4d>(matrices), false).IsOk());
        auto same = GetEffectArrayMatrixValue(effect, ArrayName, 0, false);
        REQUIRE(same.IsOk());
        for (usize cell = 0; cell < MatrixValues; ++cell) {
            CHECK(same.Value().m[cell] == plain.m[cell]);
        }

        Array<Mat4d> rebased(rig.allocator);
        REQUIRE(GetEffectArrayMatrices(effect, ArrayName, rebased, true).IsOk());
        REQUIRE(rebased.Size() == 1);
        CHECK(rebased[0].m[MatrixTranslation + 0] == EffectLocation.x + LocalOffsets[1].x);
        CHECK(rebased[0].m[MatrixTranslation + 1] == EffectLocation.y + LocalOffsets[1].y);
        CHECK(rebased[0].m[MatrixTranslation + 2] == EffectLocation.z + LocalOffsets[1].z);
        CHECK(rebased[0].m[ProjectiveCell] == ProjectiveValue);
    });
}

} // namespace rocks::plume_effect_array_port_test

#endif
