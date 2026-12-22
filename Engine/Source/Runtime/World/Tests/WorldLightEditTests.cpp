#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LightUnits.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/RectLightComponent.h>
#include <World/Lights/RenderLightScene.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/Lights/SpotLightComponent.generated.h>
#include <World/Lights/SpotLightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 광원 필드 편집 시험이다(Docs/Design/EngineRuntime 24.2.9절 — CR8, ERD170): 필드마다 setter, 편집·
// undo의 값과 렌더 광원 갱신, Static 광원, 범위 맞춤, 함께 바뀌는 필드, 편집할 수 없는 단위.
#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
namespace world_light_edit_tests_file {

namespace {

constexpr usize MaxUndoFields = 4;

// 넣고 뺀 광원 수와 값 dirty 수를 센다.
class CountingLightScene final : public RenderLightScene {
public:
    Result<SlotHandle> AddLight(ObjectHandle) noexcept override {
        ++added;
        return Result<SlotHandle>::Success(SlotHandle{added, 1});
    }

    void RemoveLight(SlotHandle) noexcept override {
        ++removed;
    }

    void MarkLightTransformDirty(SlotHandle) noexcept override {
    }

    void MarkLightValuesDirty(SlotHandle) noexcept override {
        ++dirty;
    }

    uint32 added = 0;
    uint32 removed = 0;
    uint32 dirty = 0;
};

// World 하나와 광원 하나다.
struct LightRig {
    explicit LightRig(WorldKind kind = WorldKind::Editor) noexcept
        : types(allocator), modules(types, allocator) {
        WorldDesc desc;
        desc.name = "LightEdit";
        desc.context = {0x4c494748544544ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        ready = RegisterWorldTypes(modules).IsOk();
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!ready || !created) {
            ready = false;
            return;
        }

        world = Move(created.Value());
        ready = world->Initialize().IsOk() && world->SetRenderLightScene(&scene).IsOk();
    }

    ~LightRig() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Add() noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return false;
        }

        auto added = world->AddComponent<T>(actor.Value());
        light = added ? added.Value() : ObjectHandle{};
        lightType = GeneratedType<T>::Id();
        return !light.IsNull();
    }

    template <class T, class Read>
    auto Of(Read&& read) noexcept {
        auto value = world->With<T>(light, [&](T& component) noexcept { return read(component); });
        return value ? value.Value() : decltype(read(*static_cast<T*>(nullptr))){};
    }

    bool PathOf(StringView field, PropertyPathBuffer& out) noexcept {
        auto type = types.Acquire(lightType);
        return type && ParsePropertyPath(type.Value(), field, out).IsOk();
    }

    // 사용자가 field를 value로 바꾼다. 쓰지 않았으면(같은 값) 거짓이다.
    bool Edit(StringView field, const FieldValue& value) noexcept {
        PropertyPathBuffer path;
        if (!PathOf(field, path)) {
            return false;
        }

        const ObjectHandle targets[] = {light};
        auto edited = EditField(world->Objects(), world->Access(), targets, path.View(), value,
                                EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1 && edited.Value().failed == 0;
    }

    bool Edit(StringView field, float number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Float32;
        value.float32 = number;
        return Edit(field, value);
    }

    bool Edit(StringView field, double number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Float64;
        value.float64 = number;
        return Edit(field, value);
    }

    bool Edit(StringView field, int32 number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        return Edit(field, value);
    }

    bool Edit(StringView field, bool on) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Bool;
        value.boolean = on;
        return Edit(field, value);
    }

    bool Edit(StringView field, LightUnits units) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<LightUnits>::Id();
        value.signedInteger = static_cast<int64>(units);
        return Edit(field, value);
    }

    // 렌더 광원을 만들거나 없앤다(편집 frame 하나).
    bool Frame() noexcept {
        return world->UpdateEditorFrame(0.0).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    CountingLightScene scene;
    UniquePtr<World> world;
    ObjectHandle light;
    TypeId lightType{};
    bool ready = false;
};

// 편집이 바꾼다고 알린 필드(항목과 동반 필드)의 전 값을 두었다가 되돌린다.
class EditRecorder final : public EditObserver {
public:
    explicit EditRecorder(LightRig& rig) noexcept : rig_(rig), observers_(rig.allocator) {
        ready = observers_.Add(*this).IsOk();
        rig_.world->Objects().SetEditObservers(&observers_);
    }

    ~EditRecorder() {
        rig_.world->Objects().SetEditObservers(nullptr);
    }

    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        count = 0;
        Record(batch.items[0].path.steps[0].fieldId);
        for (const EditCompanion& companion : batch.companions) {
            Record(companion.field);
        }
    }

    void OnAfterEdit(const EditBatch&) noexcept override {
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    bool Undo() noexcept {
        DetachedValue* boxes[MaxUndoFields] = {};
        for (usize index = 0; index < count; ++index) {
            boxes[index] = values_[index].Get();
        }

        const UndoTarget targets[] = {{rig_.light, Span<const Guid>(fields_, count),
                                       Span<DetachedValue* const>(boxes, count)}};
        return ApplyUndo(rig_.world->Objects(), rig_.world->Access(),
                         Span<const UndoTarget>(targets, 1))
            .IsOk();
    }

    bool ready = false;
    usize count = 0;

private:
    void Record(Guid field) noexcept {
        auto box = UniquePtr<DetachedValue>::TryMake(rig_.allocator,
                                                     rig_.world->Objects().ObjectAllocator());
        ready = ready && count < MaxUndoFields && box &&
                CaptureUndoValue(rig_.world->Objects(), rig_.world->Access(), rig_.light, field,
                                 *box.Value())
                    .IsOk();
        if (!ready) {
            return;
        }

        fields_[count] = field;
        values_[count] = Move(box.Value());
        ++count;
    }

    LightRig& rig_;
    EditObservers observers_;
    Guid fields_[MaxUndoFields];
    UniquePtr<DetachedValue> values_[MaxUndoFields];
};

// T의 광원 편집 필드 가운데 setter, 통지, Apply가 없는 것의 수다(편집 필드가 없으면 1). 이름을 시험
// 출력에 남긴다. EditorOnly 필드는 통지와 Apply를 갖지 않는다(RMC2901).
template <class T>
uint32 BrokenEditFields(LightRig& rig) noexcept {
    auto type = rig.types.Acquire(GeneratedType<T>::Id());
    auto scene = rig.types.Acquire(GeneratedType<SceneComponent>::Id());
    if (!type || !scene) {
        test::RecordFailure("light type is not registered", __FILE__, __LINE__);
        return 1;
    }

    uint32 edited = 0;
    uint32 broken = 0;
    const Span<const FieldSchema> fields = type.Value().Schema().fields;
    for (usize index = 0; index < fields.Size(); ++index) {
        const FieldSchema& field = fields[index];
        const bool editable =
            field.editor != nullptr && field.editor->exposure == EditExposure::Edit;
        // SceneComponent의 필드는 이 시험의 몫이 아니다(mobility는 구조 명령이다 — WE-D9).
        if (!editable || scene.Value().FieldIndex(field.id) != TypeLease::NoField) {
            continue;
        }

        ++edited;
        const RuntimeFieldOps* const ops = type.Value().FieldOps(index);
        const bool updates =
            ops != nullptr && (HasFlag(field.flags, FieldFlags::EditorOnly) ||
                               (HasFlag(field.flags, FieldFlags::Notify) && ops->apply != nullptr));
        if (ops == nullptr || ops->setter == nullptr || !updates) {
            ++broken;
            test::RecordFailure(field.name.Data(), __FILE__, __LINE__);
        }
    }

    if (edited == 0) {
        test::RecordFailure("light type has no edit fields", __FILE__, __LINE__);
        return 1;
    }

    return broken;
}

// 편집한 값이 범위 안의 값으로 끝나는지다.
template <class T, class Value, class Read>
bool Settles(LightRig& rig, StringView field, Value given, Value expected, Read&& read) noexcept {
    return rig.Edit(field, given) && rig.Of<T>(read) == expected;
}

} // namespace

TEST(LightEdit_EveryEditFieldHasASetter) {
    LightRig rig;
    REQUIRE(rig.ready);
    CHECK(BrokenEditFields<DirectionalLightComponent>(rig) == 0);
    CHECK(BrokenEditFields<PointLightComponent>(rig) == 0);
    CHECK(BrokenEditFields<SpotLightComponent>(rig) == 0);
    CHECK(BrokenEditFields<RectLightComponent>(rig) == 0);
    CHECK(BrokenEditFields<SkyLightComponent>(rig) == 0);
}

// 편집과 undo는 값과 렌더 광원을 함께 바꾼다. 세기 0은 광원을 빼고, 같은 값은 쓰지 않는다.
TEST(LightEdit_WritesAndUpdatesTheRenderLight) {
    LightRig rig;
    REQUIRE(rig.ready && rig.Add<PointLightComponent>() && rig.Frame());
    REQUIRE(rig.scene.added == 1);
    const auto intensity = [](const PointLightComponent& light) noexcept {
        return light.Intensity();
    };
    const float initial = rig.Of<PointLightComponent>(intensity);
    EditRecorder recorder(rig);
    uint32 dirty = rig.scene.dirty;
    REQUIRE(rig.Edit("intensity", 12.0f));
    CHECK(recorder.ready && recorder.count == 1);
    CHECK(rig.Of<PointLightComponent>(intensity) == 12.0f);
    CHECK(rig.scene.dirty == dirty + 1);

    // 같은 값이다.
    dirty = rig.scene.dirty;
    CHECK(!rig.Edit("intensity", 12.0f));
    CHECK(rig.scene.dirty == dirty);
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<PointLightComponent>(intensity) == initial);
    CHECK(rig.scene.dirty == dirty + 1);

    REQUIRE(rig.Edit("intensity", 0.0f) && rig.Frame());
    CHECK(rig.scene.added == 1 && rig.scene.removed == 1);
    REQUIRE(recorder.Undo() && rig.Frame());
    CHECK(rig.Of<PointLightComponent>(intensity) == initial);
    CHECK(rig.scene.added == 2 && rig.scene.removed == 1);
}

// 실행 중 API가 거부하는 Static 광원에도 편집은 쓴다.
TEST(LightEdit_StaticLightAcceptsEdits) {
    LightRig rig(WorldKind::Game);
    REQUIRE(rig.ready && rig.world->BeginPlay() && rig.Add<PointLightComponent>());
    const bool refused = rig.Of<PointLightComponent>([](PointLightComponent& light) noexcept {
        light.SetMobility(ComponentMobility::Static);
        return !light.SetIntensity(3.0f);
    });
    CHECK(refused);
    REQUIRE(rig.Edit("intensity", 3.0f));
    CHECK(rig.Of<PointLightComponent>(
              [](const PointLightComponent& light) noexcept { return light.Intensity(); }) == 3.0f);
}

TEST(LightEdit_ClampsToTheUnrealRange) {
    {
        LightRig rig;
        REQUIRE(rig.ready && rig.Add<PointLightComponent>());
        using Light = PointLightComponent;
        CHECK(Settles<Light>(rig, "intensity", -1.0f, 0.0f,
                             [](const Light& light) noexcept { return light.Intensity(); }));
        CHECK(Settles<Light>(rig, "specularScale", 2.0f, 1.0f,
                             [](const Light& light) noexcept { return light.SpecularScale(); }));
        CHECK(Settles<Light>(rig, "sourceRadius", -5.0f, 0.0f,
                             [](const Light& light) noexcept { return light.SourceRadius(); }));
        CHECK(Settles<Light>(
            rig, "lightFalloffExponent", 0.0f, Light::MinLightFalloffExponent,
            [](const Light& light) noexcept { return light.LightFalloffExponent(); }));
        CHECK(Settles<Light>(
            rig, "inverseExposureBlend", 3.0f, 1.0f,
            [](const Light& light) noexcept { return light.InverseExposureBlend(); }));
        CHECK(Settles<Light>(
            rig, "lightFunctionFadeDistance", -1.0f, Light::MinLightFunctionFadeDistance,
            [](const Light& light) noexcept { return light.LightFunctionFadeDistance(); }));
        CHECK(
            Settles<Light>(rig, "disabledBrightness", -1.0f, 0.0f,
                           [](const Light& light) noexcept { return light.DisabledBrightness(); }));
        // 축척은 성분마다 맞추고 나머지 성분은 그대로다.
        CHECK(Settles<Light>(
            rig, "lightFunctionScale.y", 0.0, Light::MinLightFunctionScale,
            [](const Light& light) noexcept { return light.LightFunctionScale().y; }));
        CHECK(rig.Of<Light>([](const Light& light) noexcept {
            return light.LightFunctionScale().x;
        }) == Light::DefaultLightFunctionScale);
        CHECK(Settles<Light>(rig, "lightBakeSettings.indirectLightingSaturation", -1.0f, 0.0f,
                             [](const Light& light) noexcept {
                                 return light.LightBakeSettings().indirectLightingSaturation;
                             }));
        // EV는 음수가 뜻이 있는 값이다.
        REQUIRE(rig.Edit("intensityUnits", LightUnits::EV));
        CHECK(Settles<Light>(rig, "intensity", -2.0f, -2.0f,
                             [](const Light& light) noexcept { return light.Intensity(); }));
    }

    {
        LightRig rig;
        REQUIRE(rig.ready && rig.Add<RectLightComponent>());
        CHECK(Settles<RectLightComponent>(
            rig, "sourceWidth", 0.0f, RectLightComponent::MinSourceSize,
            [](const RectLightComponent& light) noexcept { return light.SourceWidth(); }));
        CHECK(Settles<RectLightComponent>(
            rig, "barnDoorAngle", 120.0f, RectLightComponent::MaxBarnDoorAngle,
            [](const RectLightComponent& light) noexcept { return light.BarnDoorAngle(); }));
        CHECK(Settles<RectLightComponent>(
            rig, "barnDoorLength", 0.0f, RectLightComponent::MinBarnDoorLength,
            [](const RectLightComponent& light) noexcept { return light.BarnDoorLength(); }));
        CHECK(Settles<RectLightComponent>(rig, "lightFunctionConeAngle", 120.0f,
                                          RectLightComponent::MaxLightFunctionConeAngle,
                                          [](const RectLightComponent& light) noexcept {
                                              return light.LightFunctionConeAngle();
                                          }));
    }

    {
        LightRig rig;
        REQUIRE(rig.ready && rig.Add<DirectionalLightComponent>());
        CHECK(Settles<DirectionalLightComponent>(
            rig, "dynamicShadowCascades", 99, DirectionalLightComponent::MaxShadowCascades,
            [](const DirectionalLightComponent& light) noexcept {
                return light.DynamicShadowCascades();
            }));
        CHECK(
            Settles<DirectionalLightComponent>(rig, "lightSourceAngle", -1.0f, 0.0f,
                                               [](const DirectionalLightComponent& light) noexcept {
                                                   return light.LightSourceAngle();
                                               }));
    }

    {
        LightRig rig;
        REQUIRE(rig.ready && rig.Add<SkyLightComponent>());
        CHECK(Settles<SkyLightComponent>(
            rig, "cubemapResolution", 100, 128,
            [](const SkyLightComponent& light) noexcept { return light.CubemapResolution(); }));
    }
}

// 편집이 함께 바꾸는 필드는 동반 필드로 알려 undo가 같이 되돌린다.
TEST(LightEdit_LinkedFieldsUndoTogether) {
    LightRig rig;
    REQUIRE(rig.ready && rig.Add<SpotLightComponent>());
    using Light = SpotLightComponent;
    const auto inner = [](const Light& light) noexcept { return light.InnerConeAngle(); };
    const auto outer = [](const Light& light) noexcept { return light.OuterConeAngle(); };
    const auto intensity = [](const Light& light) noexcept { return light.Intensity(); };
    const auto units = [](const Light& light) noexcept { return light.IntensityUnits(); };
    const float firstInner = rig.Of<Light>(inner);
    const float firstOuter = rig.Of<Light>(outer);
    EditRecorder recorder(rig);
    REQUIRE(rig.Edit("innerConeAngle", 60.0f));
    CHECK(recorder.ready && recorder.count == 2);
    CHECK(rig.Of<Light>(inner) == 60.0f && rig.Of<Light>(outer) == 60.0f);
    REQUIRE(rig.Edit("outerConeAngle", 20.0f));
    CHECK(rig.Of<Light>(inner) == 20.0f && rig.Of<Light>(outer) == 20.0f);
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<Light>(inner) == 60.0f && rig.Of<Light>(outer) == 60.0f);
    // 같은 기록의 재적용은 redo다.
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<Light>(inner) == 20.0f && rig.Of<Light>(outer) == 20.0f);
    REQUIRE(rig.Edit("innerConeAngle", firstInner) && rig.Edit("outerConeAngle", firstOuter));

    // EV의 음수 세기는 다른 단위에서 0이 된다.
    REQUIRE(rig.Edit("intensityUnits", LightUnits::EV) && rig.Edit("intensity", -3.0f));
    REQUIRE(rig.Edit("intensityUnits", LightUnits::Candelas));
    CHECK(recorder.ready && recorder.count == 2);
    CHECK(rig.Of<Light>(intensity) == 0.0f);
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<Light>(intensity) == -3.0f && rig.Of<Light>(units) == LightUnits::EV);

    REQUIRE(rig.Edit("useInverseSquaredFalloff", false));
    CHECK(recorder.ready && recorder.count == 3);
    CHECK(rig.Of<Light>(intensity) == 0.0f && rig.Of<Light>(units) == LightUnits::Unitless);
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<Light>(intensity) == -3.0f && rig.Of<Light>(units) == LightUnits::EV);
}

TEST(LightEdit_UnitsNeedInverseSquaredFalloff) {
    LightRig rig;
    REQUIRE(rig.ready && rig.Add<PointLightComponent>());
    PropertyPathBuffer path;
    REQUIRE(rig.PathOf("intensityUnits", path));
    const ObjectHandle targets[] = {rig.light};
    auto refused = CanEditTargets(rig.world->Objects(), rig.world->Access(), targets, path.View());
    REQUIRE(refused);
    CHECK(refused.Value() == NoTargetIndex);
    REQUIRE(rig.Edit("useInverseSquaredFalloff", false));
    refused = CanEditTargets(rig.world->Objects(), rig.world->Access(), targets, path.View());
    REQUIRE(refused);
    CHECK(refused.Value() == 0);
    CHECK(!rig.Edit("intensityUnits", LightUnits::Candelas));
}

} // namespace world_light_edit_tests_file
#endif
