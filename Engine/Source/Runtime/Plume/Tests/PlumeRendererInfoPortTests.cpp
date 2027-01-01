#include "../Private/PlumeMeshRendererInfoRuntime.h"
#include "../Private/PlumeSpriteRendererInfoRuntime.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Plume/EmitterPropertiesPort.generated.h>
#include <Plume/MeshRendererInfoPort.generated.h>
#include <Plume/PlumeCollectPortIssues.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeMeshBoundsLookup.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortCallUpgrade.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortCopySource.h>
#include <Plume/PlumePortCopyTarget.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortGpuDesc.h>
#include <Plume/PlumePortGpuFunction.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>
#include <Plume/PlumePortIssueKindDesc.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumePortSpecifierValue.h>
#include <Plume/PlumePortTargets.h>
#include <Plume/PlumeRendererInSystem.h>
#include <Plume/PlumeRendererInfoIssues.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererSourceMode.h>
#include <Plume/PlumeSpriteAlignment.h>
#include <Plume/PlumeSpriteFacing.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/RendererInfoPortBase.generated.h>
#include <Plume/SpriteRendererInfoPort.generated.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// PU8f3 렌더러 정보 포트 단위 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.12절): 두 class 서술·enum 셋·이름 예약(Description),
// 실행 객체 값·메시 경계 경고·실패(Runtime), 결합 거절·행 실행·같음·복사(Functions), 편집기 문제
// 판정(Issues), 시스템 안 렌더러 판정(InSystem).
namespace plume_renderer_info_port_tests_file {

using namespace rocks;
using plume_compiler_test::PlumeCompilerTestLogs;

namespace {

constexpr uint64 RendererPackageId = 0x9310;
constexpr uint64 SystemPackageId = 0x9311;
constexpr uint64 EmitterPackageId = 0x9312;
constexpr uint64 SecondEmitterPackageId = 0x9313;
constexpr uint64 DisabledEmitterPackageId = 0x9314;
constexpr uint64 OtherSystemPackageId = 0x9315;
constexpr uint64 OtherEmitterPackageId = 0x9316;
constexpr uint64 VersionIdHigh = 0x504c524956455253ull;

constexpr uint32 Axes = 3;
constexpr int32 VmTrue = -1;
constexpr int32 VmFalse = 0;
constexpr usize SpriteFunctionCount = 5;
// Sprite 함수 차례에서 enum 출력 함수(GetSourceMode·GetAlignment·GetFacingMode)의 첫·끝 자리다.
constexpr usize FirstEnumFunction = 1;
constexpr usize LastEnumFunction = 3;
constexpr usize MeshFunctionCount = 3;
constexpr uint32 SpriteVersion = 0;
constexpr uint32 MeshVersion = 1;
constexpr uint32 ScalarOutputs = 1;
constexpr uint32 SubUvOutputs = 3;
constexpr uint32 BoundsInputs = 1;
constexpr uint32 BoundsOutputs = 9;
constexpr uint32 OtherFunctionVersion = 2;
constexpr StringView OtherFunction = "GetSomethingElse";
constexpr int32 MaxRows = 8;
constexpr uint32 MaxOutputs = BoundsOutputs;
constexpr int32 SetupRows = 4;

// 값을 바꾼 sprite 렌더러의 SubUV 크기다(9.14.12절 — (4, 2)).
constexpr double ChangedSubImageX = 4.0;
constexpr double ChangedSubImageY = 2.0;
// 메시 원소 여섯: Found 상자(scale (2, −1, 0.5)), 빈 참조, NoRenderData, NotFound, 같은
// NoRenderData 메시 한 번 더(목록 null이면 원소마다 경고 — 2), 무효 상자로 Found(0 상자·경고 없음).
constexpr usize MeshEntryCount = 6;
// 무효 상자(min > max — 빈 메시)다.
constexpr double InvalidLow = 1.0;
constexpr double InvalidHigh = -1.0;
constexpr int32 RepeatedNoDataWarnings = 2;
constexpr double FoundLow[Axes] = {-1.0, -2.0, -3.0};
constexpr double FoundHigh[Axes] = {1.0, 2.0, 3.0};
constexpr double FoundScale[Axes] = {2.0, -1.0, 0.5};
// 음수 scale의 뒤집힌 min·max는 그대로다(PUD304).
constexpr float ScaledLow[Axes] = {-2.0f, 2.0f, -1.5f};
constexpr float ScaledHigh[Axes] = {2.0f, -2.0f, 1.5f};
// Functions 시험 마지막 원소의 상자다(scale (1, 1, 1) — 경계가 그대로, clamp 끝 원소를 가려낸다).
constexpr double LastLow[Axes] = {-0.5, -0.25, -4.0};
constexpr double LastHigh[Axes] = {3.0, 1.0, 0.5};
constexpr float LastLowFloat[Axes] = {-0.5f, -0.25f, -4.0f};
constexpr float LastHighFloat[Axes] = {3.0f, 1.0f, 0.5f};
constexpr StringView PortLabel = "Fx port 0";
constexpr StringView GpuInclude = "/Engine/Private/Plume/Ports/PlumeRendererInfoPort.rsh";
constexpr usize SpriteGpuWords = 7;
constexpr usize MeshGpuWords = 5;
constexpr uint32 MeshDataFloats = 6;
// GPU word 시험의 MeshIndex 행이다(clamp 양 끝·int32 끝 — 08.29.4절).
constexpr int32 GpuIndexRows = 7;
constexpr int32 GpuMeshIndices[GpuIndexRows] = {
    -1, 0, 1, 2, 3, NumericLimits<int32>::Min(), NumericLimits<int32>::Max()};
constexpr const char* SpriteWordsError =
    "Plume sprite renderer info port got {Count} GPU words instead of {Words}";
constexpr const char* MeshWordsError =
    "Plume mesh renderer info port got {Count} GPU words instead of {Words}";
// Issues 시험 포트 이름 "Port0"의 끝 글자 자리다(만든 차례로 A, B, …).
constexpr usize PortNameSuffix = 4;

constexpr const char* NoRenderDataWarning =
    "Plume mesh renderer info port {Port} mesh {Slot}:{Generation} has no render data; the port "
    "reads zero bounds";
constexpr const char* NotFoundWarning = "Plume mesh renderer info port {Port} mesh "
                                        "{Slot}:{Generation} was not found; the port reads zero "
                                        "bounds";
constexpr const char* NoLookupError =
    "Plume mesh renderer info port {Port} has meshes but no mesh bounds lookup";
constexpr const char* LookupFailedError =
    "Plume mesh renderer info port {Port} mesh bounds lookup failed ({Error})";

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

Guid VersionId(uint64 low) noexcept {
    return Guid{VersionIdHigh, low};
}

// 메시 handle마다 정한 결과를 돌려주는 찾기다(모르는 handle은 NotFound).
class FixedLookup final : public PlumeMeshBoundsLookup {
public:
    struct Entry {
        ObjectHandle mesh;
        PlumeMeshBoundsResult result;
    };

    explicit FixedLookup(Span<const Entry> entries) noexcept : entries_(entries) {
    }

    PlumeMeshBoundsResult Find(const ObjectRef<StaticMesh>& mesh) const noexcept override {
        for (const Entry& entry : entries_) {
            if (entry.mesh == mesh.Handle()) {
                return entry.result;
            }
        }

        return PlumeMeshBoundsResult{};
    }

private:
    Span<const Entry> entries_;
};

PlumeMeshBoundsResult Status(PlumeMeshBoundsStatus status) noexcept {
    PlumeMeshBoundsResult result;
    result.status = status;
    return result;
}

// 패키지 여럿에 렌더러·이미터·시스템 객체를 만드는 장면이다. 패키지마다 대표 자산 하나다.
struct InfoScene {
    static constexpr usize MaxPackages = 8;

    InfoScene() noexcept {
        ready = env.Ready() && RegisterMeshTypes(env.modules).IsOk() &&
                RegisterPlumeTypes(env.modules).IsOk() && RegisterPlumeEngineTypes().IsOk();
        holder = ready ? NewAsset(RendererPackageId, TypeIdOf<PlumeEmitter>()) : ObjectHandle{};
        ready = ready && !holder.IsNull();
    }

    ObjectRegistry& Registry() noexcept {
        return *env.source;
    }

    ObjectAccessContext Access() noexcept {
        return Registry().OwnerAccess();
    }

    // 새 에디터 패키지와 type 대표 자산이다(실패면 null).
    ObjectHandle NewAsset(uint64 id, TypeId type) noexcept {
        if (packageCount == MaxPackages) {
            return ObjectHandle{};
        }

        auto made = NewPackage(Registry(), Access(), asset_test::FixedId(id), PackageKind::Editor);
        if (!made) {
            return ObjectHandle{};
        }

        const ObjectHandle package = made.Value().Handle();
        packages[packageCount++] = Move(made.Value());
        return asset_test::Make<Asset>(Registry(), type, package, "");
    }

    template <class T>
    ObjectHandle New(ObjectHandle outer, StringView name) noexcept {
        return asset_test::Make<Object>(Registry(), TypeIdOf<T>(), outer, name);
    }

    template <class T>
    T* At(ObjectHandle handle) noexcept {
        return asset_test::Pointer<T>(Registry(), handle);
    }

    // owner Borrow를 쥔 채 fn(value)를 부른다(Registry 참조·원소 변경 규칙).
    template <class T, class Fn>
    bool With(ObjectHandle owner, Fn&& fn) noexcept {
        return asset_test::WithBorrow<T>(Registry(), owner, fn);
    }

    // port 참조 칸을 target으로 둔다.
    template <class T, class Field>
    bool SetRef(ObjectHandle owner, Field T::* field, ObjectHandle target) noexcept {
        return With<T>(owner, [&](T& value) noexcept {
            return Registry().SetReference(Access(), owner, value.*field, target).IsOk();
        });
    }

    template <class T, class Field>
    bool AddRef(ObjectHandle owner, Field T::* field, ObjectHandle target) noexcept {
        return With<T>(owner, [&](T& value) noexcept {
            return Registry().AddReference(Access(), owner, value.*field, target).IsOk();
        });
    }

    // emitter 아래 판 하나(id)를 만들고 versions에 더한다.
    ObjectHandle NewVersion(ObjectHandle emitter, StringView name, Guid id) noexcept {
        const ObjectHandle version = New<PlumeEmitterVersion>(emitter, name);
        if (version.IsNull() ||
            !With<PlumeEmitterVersion>(version,
                                       [&](PlumeEmitterVersion& value) noexcept {
                                           value.version.id = id;
                                           return true;
                                       }) ||
            !AddRef(emitter, &PlumeEmitter::versions, version)) {
            return ObjectHandle{};
        }

        return version;
    }

    // version 아래 T 렌더러를 만들고 listed면 renderers에 더한다.
    template <class T>
    ObjectHandle NewRenderer(ObjectHandle version, StringView name, bool listed) noexcept {
        const ObjectHandle renderer = New<T>(version, name);
        if (renderer.IsNull() ||
            (listed && !AddRef(version, &PlumeEmitterVersion::renderers, renderer))) {
            return ObjectHandle{};
        }

        return renderer;
    }

    // system에 slot을 하나 더한다(emitterVersion이 빈 Guid면 노출 판).
    bool AddSlot(ObjectHandle system, ObjectHandle emitter, Guid emitterVersion,
                 bool enabled) noexcept {
        return With<PlumeSystem>(system, [&](PlumeSystem& value) noexcept {
            auto added = Registry().AddElement(Access(), system, value.emitters);
            if (!added) {
                return false;
            }

            PlumeEmitterSlot& slot = value.emitters[added.Value()];
            slot.enabled = enabled;
            slot.emitterVersion = emitterVersion;
            return Registry()
                .SetElementReference(Access(), system, value.emitters, added.Value(), slot.emitter,
                                     emitter)
                .IsOk();
        });
    }

    // mesh 렌더러에 원소를 하나 더한다(mesh가 null이면 빈 참조). scale은 원소 scale이다.
    bool AddMesh(ObjectHandle renderer, ObjectHandle mesh, const Vec3d& scale) noexcept {
        return With<PlumeMeshRendererProperties>(
            renderer, [&](PlumeMeshRendererProperties& value) noexcept {
                auto added = Registry().AddElement(Access(), renderer, value.meshes);
                if (!added) {
                    return false;
                }

                PlumeMeshRendererMesh& entry = value.meshes[added.Value()];
                entry.scale = scale;
                return mesh.IsNull() || Registry()
                                            .SetElementReference(Access(), renderer, value.meshes,
                                                                 added.Value(), entry.mesh, mesh)
                                            .IsOk();
            });
    }

    PlumePortRuntimeSource Source() noexcept {
        source.registry = &Registry();
        access = Access();
        source.access = &access;
        source.label = PortLabel;
        return source;
    }

    asset_test::AssetEnv env;
    RootRef<Package> packages[MaxPackages];
    usize packageCount = 0;
    ObjectHandle holder;
    ObjectAccessContext access;
    PlumePortRuntimeSource source;
    bool ready = false;
};

PlumePortBindInfo Info(StringView function, uint32 version, uint32 inputs,
                       uint32 outputs) noexcept {
    PlumePortBindInfo info;
    info.function = function;
    info.functionVersion = version;
    info.inputCount = inputs;
    info.outputCount = outputs;
    return info;
}

// 함수 하나를 rows행으로 부른 출력이다(int 출력은 ints, float 출력은 floats — 출력 차례 자리).
struct CallRun {
    int32 ints[MaxOutputs][MaxRows] = {};
    float floats[MaxOutputs][MaxRows] = {};
};

// bound를 rows행으로 부른다. intOutputs[o]가 참이면 출력 o는 int 열이다. input이 비지 않으면 행마다
// int 입력 열(성분 하나), constant가 있으면 상수 레지스터 입력이다.
bool RunCall(const PlumeVmBoundExternal& bound, StringView function, Span<const bool> intOutputs,
             Span<const int32> input, const int32* constant, int32 rows, CallRun& out) noexcept {
    const uint32 outputs = static_cast<uint32>(intOutputs.Size());
    const uint8 inputs = (!input.IsEmpty() || constant != nullptr) ? 1 : 0;
    uint16 intCount = 0;
    uint16 floatCount = 0;
    for (const bool isInt : intOutputs) {
        isInt ? ++intCount : ++floatCount;
    }

    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet(
        {{0, static_cast<uint16>(input.IsEmpty() ? 0 : 1), 0}, {floatCount, intCount, 0}});
    const uint16 external =
        builder.AddExternal(0, function, inputs, static_cast<uint8>(outputs), 0);
    uint16 inputRegister = 0;
    if (!input.IsEmpty()) {
        inputRegister = builder.AddRegisters(1);
        builder.Emit(PlumeVmOp::InputDataInt32, {dataSet, 0, inputRegister});
    } else if (constant != nullptr) {
        inputRegister = builder.LiteralInt(*constant);
    }

    const uint16 first = builder.AddRegisters(static_cast<uint16>(outputs));
    uint16 words[2 + MaxOutputs] = {external};
    uint16 used = 1;
    if (inputs != 0) {
        words[used++] = inputRegister;
    }

    for (uint32 output = 0; output < outputs; ++output) {
        words[used++] = static_cast<uint16>(first + output);
    }

    builder.Emit(PlumeVmOp::ExternalFuncCall, Span<const uint16>(words, used));
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(VmTrue)});
    uint16 intColumn = 0;
    uint16 floatColumn = 0;
    for (uint32 output = 0; output < outputs; ++output) {
        const uint16 at = static_cast<uint16>(first + output);
        if (intOutputs[output]) {
            builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, intColumn++, at});
        } else {
            builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, floatColumn++, at});
        }
    }

    builder.Emit(PlumeVmOp::Done, {});
    Array<uint8> bytes(TestAllocator());
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!builder.Finish(bytes) || !PlumeVmProgram::Load(bytes.View(), program, rejection)) {
        return false;
    }

    int32* intColumns[MaxOutputs] = {};
    float* floatColumns[MaxOutputs] = {};
    intColumn = 0;
    floatColumn = 0;
    for (uint32 output = 0; output < outputs; ++output) {
        if (intOutputs[output]) {
            intColumns[intColumn++] = out.ints[output];
        } else {
            floatColumns[floatColumn++] = out.floats[output];
        }
    }

    const int32* inputColumns[] = {input.Data()};
    PlumeVmDataSetBinding binding;
    binding.inputInt32 = Span<const int32* const>(inputColumns, input.IsEmpty() ? 0 : 1);
    binding.inputRowCount = input.IsEmpty() ? 0 : rows;
    binding.outputFloat = Span<float* const>(floatColumns, floatCount);
    binding.outputInt32 = Span<int32* const>(intColumns, intCount);
    binding.outputCapacity = rows;
    PlumeVmExecuteArgs args;
    args.rowCount = rows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = Span<const PlumeVmBoundExternal>(&bound, 1);
    auto ran = ExecutePlumeVm(program, args);
    return ran && ran.Value().outputCount[0] == rows;
}

// 서술 desc의 함수 name이 판 version·Member·역할 0·CPU이고 입력·출력 이름·타입이 names·types인지
// 본다.
bool FunctionIs(PlumeTypeId type, StringView name, uint32 version,
                Span<const StringView> inputNames, Span<const StringView> inputTypes,
                Span<const StringView> outputNames, Span<const StringView> outputTypes) noexcept {
    const PlumePortFunction* function = PlumePortRegistry::FindFunction(type, name);
    if (function == nullptr || function->version != version ||
        function->flags != PlumePortFunctionFlags::Member || function->roles != 0 ||
        function->targets != (PlumePortTargets::Cpu | PlumePortTargets::Gpu) ||
        !function->specifiers.IsEmpty() || function->inputs.Size() != inputNames.Size() ||
        function->outputs.Size() != outputNames.Size()) {
        return false;
    }

    for (usize index = 0; index < inputNames.Size(); ++index) {
        if (function->inputs[index].name != inputNames[index] ||
            function->inputs[index].type != inputTypes[index]) {
            return false;
        }
    }

    for (usize index = 0; index < outputNames.Size(); ++index) {
        if (function->outputs[index].name != outputNames[index] ||
            function->outputs[index].type != outputTypes[index]) {
            return false;
        }
    }

    return true;
}

// 엔진 enum 셋(9.14.2절)이다.
constexpr StringView EngineEnumNames[] = {PlumeRendererSourceModeTypeName,
                                          PlumeSpriteAlignmentTypeName, PlumeSpriteFacingTypeName};

// 인자 타입이 내장 또는 엔진 enum 셋인가(9.11.7절 재귀 규칙 — 9.14.10절).
bool ArgumentsBuiltinOrEngineEnum(const PlumePortClassDesc& desc) noexcept {
    for (const PlumePortFunction& function : desc.functions) {
        for (const Span<const PlumePortArgument> arguments : {function.inputs, function.outputs}) {
            for (const PlumePortArgument& argument : arguments) {
                auto type = PlumeTypeRegistry::Find(argument.type);
                if (!type) {
                    return false;
                }

                bool engineEnum = false;
                for (const StringView name : EngineEnumNames) {
                    engineEnum = engineEnum || argument.type == name;
                }

                if (type.Value().value > PlumeTypes::BuiltinCount && !engineEnum) {
                    return false;
                }
            }
        }
    }

    return true;
}

struct EnumEntry {
    StringView name;
    int32 value;
};

// 엔진 enum typeName의 항목이 entries와 이름·값·차례가 같은가.
bool EnumIs(StringView typeName, Span<const EnumEntry> entries) noexcept {
    auto type = PlumeTypeRegistry::Find(typeName);
    if (!type) {
        return false;
    }

    const Span<const PlumeEnumValue> values = PlumeTypeRegistry::EnumValues(type.Value());
    if (values.Size() != entries.Size()) {
        return false;
    }

    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index].name != entries[index].name ||
            values[index].value != entries[index].value || values[index].hidden) {
            return false;
        }
    }

    return true;
}

template <class T>
const T* RuntimeAs(const UniquePtr<PlumePortRuntime>& runtime) noexcept {
    return static_cast<const T*>(runtime.Get());
}

bool BoundsAre(const PlumeMeshRendererInfoBounds& bounds, const float (&low)[Axes],
               const float (&high)[Axes]) noexcept {
    for (uint32 axis = 0; axis < Axes; ++axis) {
        if (bounds.min[axis] != low[axis] || bounds.max[axis] != high[axis]) {
            return false;
        }
    }

    return true;
}

constexpr float ZeroBox[Axes] = {};

} // namespace

TEST(PlumeRendererInfoPort_Description) {
    InfoScene scene;
    REQUIRE(scene.ready);
    // Sprite: 멤버 핀·인스턴스 데이터 없음·RefreshInPlace·User·System 막기, 함수 다섯(판 0).
    auto sprite = PlumeTypeRegistry::Find("SpriteRendererInfoPort");
    REQUIRE(sprite.IsOk());
    const PlumePortClassDesc* spriteDesc = PlumePortRegistry::Find(sprite.Value());
    REQUIRE(spriteDesc != nullptr);
    CHECK(spriteDesc->objectType == TypeIdOf<SpriteRendererInfoPort>());
    CHECK(spriteDesc->memberPinName == "SpriteRendererInfo");
    CHECK(spriteDesc->instanceDataSize == 0);
    CHECK(spriteDesc->targets == (PlumePortTargets::Cpu | PlumePortTargets::Gpu));
    // GPU 서술(08.29.2절): 두 class가 include 하나, word 7·5.
    REQUIRE(spriteDesc->gpu != nullptr);
    CHECK(spriteDesc->gpu->include == GpuInclude);
    CHECK(spriteDesc->gpu->words == 7);
    CHECK(spriteDesc->gpu->functions.Size() == SpriteFunctionCount);
    CHECK(spriteDesc->runtime == PlumePortRuntimeFlags::RefreshInPlace);
    CHECK(spriteDesc->classFlags ==
          (PlumePortClassFlags::NoUserParameter | PlumePortClassFlags::NoSystemParameter));
    CHECK(spriteDesc->upgrade == nullptr);
    CHECK(spriteDesc->functions.Size() == SpriteFunctionCount);
    const Span<const StringView> none;
    const StringView validName[] = {"IsValid"};
    const StringView boolType[] = {"bool"};
    const StringView sourceName[] = {"SourceMode"};
    const StringView sourceType[] = {PlumeRendererSourceModeTypeName};
    const StringView alignmentName[] = {"Alignment"};
    const StringView alignmentType[] = {PlumeSpriteAlignmentTypeName};
    const StringView facingName[] = {"FacingMode"};
    const StringView facingType[] = {PlumeSpriteFacingTypeName};
    const StringView subUvNames[] = {"BlendEnabled", "SubImageSize"};
    const StringView subUvTypes[] = {"bool", "vec2"};
    CHECK(FunctionIs(sprite.Value(), "IsValid", SpriteVersion, none, none, validName, boolType));
    CHECK(FunctionIs(sprite.Value(), "GetSourceMode", SpriteVersion, none, none, sourceName,
                     sourceType));
    CHECK(FunctionIs(sprite.Value(), "GetAlignment", SpriteVersion, none, none, alignmentName,
                     alignmentType));
    CHECK(FunctionIs(sprite.Value(), "GetFacingMode", SpriteVersion, none, none, facingName,
                     facingType));
    CHECK(FunctionIs(sprite.Value(), "GetSubUVDetails", SpriteVersion, none, none, subUvNames,
                     subUvTypes));
    CHECK(ArgumentsBuiltinOrEngineEnum(*spriteDesc));

    // Mesh: User만 막기, 판 올림 함수, 함수 셋(판 1).
    auto mesh = PlumeTypeRegistry::Find("MeshRendererInfoPort");
    REQUIRE(mesh.IsOk());
    const PlumePortClassDesc* meshDesc = PlumePortRegistry::Find(mesh.Value());
    REQUIRE(meshDesc != nullptr);
    CHECK(meshDesc->objectType == TypeIdOf<MeshRendererInfoPort>());
    CHECK(meshDesc->memberPinName == "MeshRendererInfo");
    CHECK(meshDesc->instanceDataSize == 0);
    CHECK(meshDesc->runtime == PlumePortRuntimeFlags::RefreshInPlace);
    CHECK(meshDesc->classFlags == PlumePortClassFlags::NoUserParameter);
    CHECK(meshDesc->targets == (PlumePortTargets::Cpu | PlumePortTargets::Gpu));
    REQUIRE(meshDesc->gpu != nullptr);
    CHECK(meshDesc->gpu->include == GpuInclude);
    CHECK(meshDesc->gpu->words == 5);
    CHECK(meshDesc->gpu->functions.Size() == MeshFunctionCount);
    for (const PlumePortGpuDesc* gpu : {spriteDesc->gpu, meshDesc->gpu}) {
        for (const PlumePortGpuFunction& function : gpu->functions) {
            CHECK(function.hlsl.StartsWith("PlumeRendererInfoPort_",
                                           StringComparison::CaseSensitive));
            CHECK(function.hlsl.EndsWith(function.name, StringComparison::CaseSensitive));
        }
    }

    REQUIRE(meshDesc->upgrade != nullptr);
    CHECK(meshDesc->functions.Size() == MeshFunctionCount);
    const StringView countName[] = {"OutNumMeshes"};
    const StringView intType[] = {"int"};
    const StringView indexName[] = {"MeshIndex"};
    const StringView boundsNames[] = {"OutMinBounds", "OutMaxBounds", "OutSize"};
    const StringView boundsTypes[] = {"vec3", "vec3", "vec3"};
    CHECK(FunctionIs(mesh.Value(), "GetNumMeshes", MeshVersion, none, none, countName, intType));
    CHECK(FunctionIs(mesh.Value(), "GetMeshLocalBounds", MeshVersion, indexName, intType,
                     boundsNames, boundsTypes));
    CHECK(FunctionIs(mesh.Value(), "GetSubUVDetails", MeshVersion, none, none, subUvNames,
                     subUvTypes));
    CHECK(ArgumentsBuiltinOrEngineEnum(*meshDesc));

    // 판 올림 함수: 판 0의 세 이름은 참, 이미 판 1이거나 모르는 이름은 거짓(9.14.5절).
    Array<PlumePortSpecifierValue> specifiers(TestAllocator());
    PlumePortCallUpgrade edit(TestAllocator(), specifiers, scene.env.names);
    for (const StringView name : {StringView("GetNumMeshes"), StringView("GetMeshLocalBounds"),
                                  StringView("GetSubUVDetails")}) {
        auto upgraded = meshDesc->upgrade(name, 0, edit);
        CHECK((upgraded && upgraded.Value()));
        auto current = meshDesc->upgrade(name, MeshVersion, edit);
        CHECK((current && !current.Value()));
    }

    // 이름·핀 이름은 그대로다(OutSize 핀은 새 서술로 핀을 다시 맞출 때 생긴다).
    CHECK(edit.renamedTo.IsEmpty());
    CHECK(edit.renames.IsEmpty());

    auto unknown = meshDesc->upgrade(OtherFunction, 0, edit);
    CHECK((unknown && !unknown.Value()));

    // 기반 class는 포트가 아니다.
    CHECK(PlumePortRegistry::FindByObjectType(TypeIdOf<RendererInfoPortBase>()).Error() ==
          ErrorCode::NotFound);

    // enum 셋: 리플렉션 enum 값과 이름·차례가 같다(9.14.2절).
    const EnumEntry sourceModes[] = {
        {"Particles", static_cast<int32>(PlumeRendererSourceMode::Particles)},
        {"Emitter", static_cast<int32>(PlumeRendererSourceMode::Emitter)}};
    const EnumEntry alignments[] = {
        {"Unaligned", static_cast<int32>(PlumeSpriteAlignment::Unaligned)},
        {"VelocityAligned", static_cast<int32>(PlumeSpriteAlignment::VelocityAligned)},
        {"CustomAlignment", static_cast<int32>(PlumeSpriteAlignment::CustomAlignment)},
        {"Automatic", static_cast<int32>(PlumeSpriteAlignment::Automatic)}};
    const EnumEntry facings[] = {
        {"FaceCamera", static_cast<int32>(PlumeSpriteFacing::FaceCamera)},
        {"FaceCameraPlane", static_cast<int32>(PlumeSpriteFacing::FaceCameraPlane)},
        {"CustomFacingVector", static_cast<int32>(PlumeSpriteFacing::CustomFacingVector)},
        {"FaceCameraPosition", static_cast<int32>(PlumeSpriteFacing::FaceCameraPosition)},
        {"FaceCameraDistanceBlend", static_cast<int32>(PlumeSpriteFacing::FaceCameraDistanceBlend)},
        {"Automatic", static_cast<int32>(PlumeSpriteFacing::Automatic)}};
    CHECK(EnumIs(PlumeRendererSourceModeTypeName, sourceModes));
    CHECK(EnumIs(PlumeSpriteAlignmentTypeName, alignments));
    CHECK(EnumIs(PlumeSpriteFacingTypeName, facings));
    for (usize index = 0; index < sizeof(alignments) / sizeof(alignments[0]); ++index) {
        CHECK(alignments[index].value == static_cast<int32>(index));
    }

    for (usize index = 0; index < sizeof(facings) / sizeof(facings[0]); ++index) {
        CHECK(facings[index].value == static_cast<int32>(index));
    }

    // 이름 예약: 대소문자를 바꾼 공개 등록은 AlreadyExists다(포트 둘·enum 셋).
    CHECK(PlumeTypeRegistry::RegisterDataPort("spriteRendererInfoPort").Error() ==
          ErrorCode::AlreadyExists);
    CHECK(PlumeTypeRegistry::RegisterDataPort("MESHRENDERERINFOPORT").Error() ==
          ErrorCode::AlreadyExists);
    const PlumeEnumValue enumValues[] = {{"A", 0, false}};
    for (const StringView name :
         {StringView("plumerenderersourcemode"), StringView("PLUMESPRITEALIGNMENT"),
          StringView("PlumeSpriteFACING")}) {
        CHECK(PlumeTypeRegistry::RegisterEnum(name, enumValues).Error() ==
              ErrorCode::AlreadyExists);
    }
}

TEST(PlumeRendererInfoPort_Runtime) {
    InfoScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle emitter = scene.holder;
    const ObjectHandle version = scene.NewVersion(emitter, "Version", VersionId(1));
    REQUIRE(!version.IsNull());

    // Sprite 빈 참조: 문맥 없이도 렌더러 기본값(UE GetDefault)이고 IsValid 거짓이다.
    const ObjectHandle spritePort = scene.New<SpriteRendererInfoPort>(scene.holder, "Sprite");
    SpriteRendererInfoPort* sprite = scene.At<SpriteRendererInfoPort>(spritePort);
    REQUIRE(sprite != nullptr);
    CHECK(sprite->spriteRenderer.Handle().IsNull());
    CHECK(sprite->RendererHandle().IsNull());
    {
        auto runtime = sprite->MakeRuntime(PlumePortRuntimeSource{});
        REQUIRE(runtime.IsOk());
        const PlumeSpriteRendererInfoValues& values =
            RuntimeAs<PlumeSpriteRendererInfoRuntime>(runtime.Value())->Values();
        CHECK(!values.valid);
        CHECK(values.sourceMode == static_cast<int32>(PlumeRendererSourceMode::Particles));
        CHECK(values.alignment == static_cast<int32>(PlumeSpriteAlignment::Automatic));
        CHECK(values.facing == static_cast<int32>(PlumeSpriteFacing::Automatic));
        CHECK(values.subImageBlend);
        CHECK((values.subImageSize[0] == 1.0f && values.subImageSize[1] == 1.0f));
    }

    // 값을 바꾼 sprite 렌더러: 값이 그대로 복사되고 IsValid 참이다.
    const ObjectHandle spriteRenderer =
        scene.NewRenderer<PlumeSpriteRendererProperties>(version, "SpriteRenderer", true);
    REQUIRE(!spriteRenderer.IsNull());
    REQUIRE(scene.With<PlumeSpriteRendererProperties>(
        spriteRenderer, [](PlumeSpriteRendererProperties& value) noexcept {
            value.sourceMode = PlumeRendererSourceMode::Emitter;
            value.alignment = PlumeSpriteAlignment::VelocityAligned;
            value.facing = PlumeSpriteFacing::FaceCameraPlane;
            value.subImageBlend = false;
            value.subImageSize = Vec2d(ChangedSubImageX, ChangedSubImageY);
            return true;
        }));
    REQUIRE(scene.SetRef(spritePort, &SpriteRendererInfoPort::spriteRenderer, spriteRenderer));
    sprite = scene.At<SpriteRendererInfoPort>(spritePort);
    REQUIRE(sprite != nullptr);
    CHECK(sprite->RendererHandle() == spriteRenderer);
    {
        auto runtime = sprite->MakeRuntime(scene.Source());
        REQUIRE(runtime.IsOk());
        const PlumeSpriteRendererInfoValues& values =
            RuntimeAs<PlumeSpriteRendererInfoRuntime>(runtime.Value())->Values();
        CHECK(values.valid);
        CHECK(values.sourceMode == static_cast<int32>(PlumeRendererSourceMode::Emitter));
        CHECK(values.alignment == static_cast<int32>(PlumeSpriteAlignment::VelocityAligned));
        CHECK(values.facing == static_cast<int32>(PlumeSpriteFacing::FaceCameraPlane));
        CHECK(!values.subImageBlend);
        CHECK((values.subImageSize[0] == static_cast<float>(ChangedSubImageX) &&
               values.subImageSize[1] == static_cast<float>(ChangedSubImageY)));
    }

    // 참조가 있는데 문맥이 없으면 InvalidArgument다.
    {
        auto runtime = sprite->MakeRuntime(PlumePortRuntimeSource{});
        CHECK((!runtime && runtime.Error() == ErrorCode::InvalidArgument));
    }

    // 다른 class 객체는 참조 칸에 들어가지 않는다(Registry 타입 검사 — MakeRuntime의 TypeMismatch
    // 길은 Registry 밖 값만 닿는다).
    const ObjectHandle meshRenderer =
        scene.NewRenderer<PlumeMeshRendererProperties>(version, "MeshRenderer", true);
    REQUIRE(!meshRenderer.IsNull());
    CHECK(!scene.SetRef(spritePort, &SpriteRendererInfoPort::spriteRenderer, meshRenderer));

    // Mesh 빈 참조: 원소 0, SubUV 기본값, 찾기 없어도 성공.
    const ObjectHandle meshPort = scene.New<MeshRendererInfoPort>(scene.holder, "Mesh");
    MeshRendererInfoPort* mesh = scene.At<MeshRendererInfoPort>(meshPort);
    REQUIRE(mesh != nullptr);
    {
        auto runtime = mesh->MakeRuntime(PlumePortRuntimeSource{});
        REQUIRE(runtime.IsOk());
        const PlumeMeshRendererInfoRuntime* value =
            RuntimeAs<PlumeMeshRendererInfoRuntime>(runtime.Value());
        CHECK(value->Bounds().IsEmpty());
        CHECK(value->SubImageBlend());
        CHECK((value->SubImageSize()[0] == 1.0f && value->SubImageSize()[1] == 1.0f));
    }

    // Mesh 값: 원소 여섯(Found·빈 참조·NoRenderData·NotFound·같은 NoRenderData·무효 상자 Found).
    // Found는 scale을 곱한 상자(뒤집힌 min·max 그대로), 나머지는 0 상자다.
    const ObjectHandle found = scene.New<StaticMesh>(scene.holder, "Found");
    const ObjectHandle noData = scene.New<StaticMesh>(scene.holder, "NoData");
    const ObjectHandle missing = scene.New<StaticMesh>(scene.holder, "Missing");
    const ObjectHandle invalid = scene.New<StaticMesh>(scene.holder, "Invalid");
    REQUIRE((!found.IsNull() && !noData.IsNull() && !missing.IsNull() && !invalid.IsNull()));
    REQUIRE(scene.AddMesh(meshRenderer, found, Vec3d(FoundScale[0], FoundScale[1], FoundScale[2])));
    REQUIRE(scene.AddMesh(meshRenderer, ObjectHandle{}, Vec3d(1.0, 1.0, 1.0)));
    REQUIRE(scene.AddMesh(meshRenderer, noData, Vec3d(1.0, 1.0, 1.0)));
    REQUIRE(scene.AddMesh(meshRenderer, missing, Vec3d(1.0, 1.0, 1.0)));
    REQUIRE(scene.AddMesh(meshRenderer, noData, Vec3d(1.0, 1.0, 1.0)));
    REQUIRE(scene.AddMesh(meshRenderer, invalid, Vec3d(1.0, 1.0, 1.0)));
    REQUIRE(scene.With<PlumeMeshRendererProperties>(
        meshRenderer, [](PlumeMeshRendererProperties& value) noexcept {
            value.subImageBlend = false;
            value.subImageSize = Vec2d(ChangedSubImageX, ChangedSubImageY);
            return true;
        }));
    REQUIRE(scene.SetRef(meshPort, &MeshRendererInfoPort::meshRenderer, meshRenderer));
    mesh = scene.At<MeshRendererInfoPort>(meshPort);
    REQUIRE(mesh != nullptr);
    PlumeMeshBoundsResult foundResult;
    foundResult.status = PlumeMeshBoundsStatus::Found;
    foundResult.box = Box<double>(Vec3d(FoundLow[0], FoundLow[1], FoundLow[2]),
                                  Vec3d(FoundHigh[0], FoundHigh[1], FoundHigh[2]));
    PlumeMeshBoundsResult invalidResult;
    invalidResult.status = PlumeMeshBoundsStatus::Found;
    invalidResult.box = Box<double>(Vec3d(InvalidLow, InvalidLow, InvalidLow),
                                    Vec3d(InvalidHigh, InvalidHigh, InvalidHigh));
    const FixedLookup::Entry entries[] = {{found, foundResult},
                                          {noData, Status(PlumeMeshBoundsStatus::NoRenderData)},
                                          {invalid, invalidResult},
                                          {missing, Status(PlumeMeshBoundsStatus::NotFound)}};
    const FixedLookup lookup(entries);
    {
        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        PlumePortRuntimeSource source = scene.Source();
        source.meshBounds = &lookup;
        auto runtime = mesh->MakeRuntime(source);
        REQUIRE(runtime.IsOk());
        const PlumeMeshRendererInfoRuntime* value =
            RuntimeAs<PlumeMeshRendererInfoRuntime>(runtime.Value());
        REQUIRE(value->Bounds().Size() == MeshEntryCount);
        CHECK(BoundsAre(value->Bounds()[0], ScaledLow, ScaledHigh));
        for (usize index = 1; index < MeshEntryCount; ++index) {
            CHECK(BoundsAre(value->Bounds()[index], ZeroBox, ZeroBox));
        }

        CHECK(!value->SubImageBlend());
        CHECK((value->SubImageSize()[0] == static_cast<float>(ChangedSubImageX) &&
               value->SubImageSize()[1] == static_cast<float>(ChangedSubImageY)));
        // 목록이 null이면 원소마다 경고다(글에 포트 표지 — 같은 메시 원소 둘이면 둘).
        CHECK(logs.Count(LogLevel::Warning, NoRenderDataWarning) == RepeatedNoDataWarnings);
        CHECK(logs.Count(LogLevel::Warning, NotFoundWarning) == 1);
    }

    // 같은 warnedMeshes로 두 포트가 같은 메시를 보면 경고가 한 번이다.
    {
        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        Array<ObjectHandle> warned(TestAllocator());
        PlumePortRuntimeSource source = scene.Source();
        source.meshBounds = &lookup;
        source.warnedMeshes = &warned;
        REQUIRE(mesh->MakeRuntime(source).IsOk());
        REQUIRE(mesh->MakeRuntime(source).IsOk());
        CHECK(warned.Size() == 2);
        CHECK(logs.Count(LogLevel::Warning, NoRenderDataWarning) == 1);
        CHECK(logs.Count(LogLevel::Warning, NotFoundWarning) == 1);
    }

    // 실패: 원소가 있는데 찾기 없음 InvalidArgument(Error 한 줄), 찾기 Failed는 그 오류, 문맥
    // 없음 InvalidArgument, 경고 목록 할당 실패 OutOfMemory.
    {
        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        auto noLookup = mesh->MakeRuntime(scene.Source());
        CHECK((!noLookup && noLookup.Error() == ErrorCode::InvalidArgument));
        CHECK(logs.Count(LogLevel::Error, NoLookupError) == 1);
        PlumeMeshBoundsResult failed;
        failed.status = PlumeMeshBoundsStatus::Failed;
        failed.error = ErrorCode::Busy;
        const FixedLookup::Entry failing[] = {{found, failed}};
        const FixedLookup failingLookup(failing);
        PlumePortRuntimeSource source = scene.Source();
        source.meshBounds = &failingLookup;
        auto lookupFailed = mesh->MakeRuntime(source);
        CHECK((!lookupFailed && lookupFailed.Error() == ErrorCode::Busy));
        CHECK(logs.Count(LogLevel::Error, LookupFailedError) == 1);
        auto noContext = mesh->MakeRuntime(PlumePortRuntimeSource{});
        CHECK((!noContext && noContext.Error() == ErrorCode::InvalidArgument));
        test::NFailAllocator failingAllocator(TestAllocator());
        Array<ObjectHandle> warned(failingAllocator);
        failingAllocator.FailFromAttempt(1);
        PlumePortRuntimeSource oom = scene.Source();
        oom.meshBounds = &lookup;
        oom.warnedMeshes = &warned;
        auto outOfMemory = mesh->MakeRuntime(oom);
        CHECK((!outOfMemory && outOfMemory.Error() == ErrorCode::OutOfMemory));
    }

    // 지운 렌더러는 빌리기 오류다(Destroyed).
    REQUIRE(scene.Registry().Discard(scene.Access(), spriteRenderer).IsOk());
    REQUIRE(scene.Registry().Discard(scene.Access(), meshRenderer).IsOk());
    sprite = scene.At<SpriteRendererInfoPort>(spritePort);
    mesh = scene.At<MeshRendererInfoPort>(meshPort);
    REQUIRE((sprite != nullptr && mesh != nullptr));
    auto spriteGone = sprite->MakeRuntime(scene.Source());
    CHECK((!spriteGone && spriteGone.Error() == ErrorCode::Destroyed));
    PlumePortRuntimeSource gone = scene.Source();
    gone.meshBounds = &lookup;
    auto meshGone = mesh->MakeRuntime(gone);
    CHECK((!meshGone && meshGone.Error() == ErrorCode::Destroyed));
}

TEST(PlumeRendererInfoPort_Functions) {
    InfoScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle version = scene.NewVersion(scene.holder, "Version", VersionId(1));
    REQUIRE(!version.IsNull());
    const ObjectHandle spriteRenderer =
        scene.NewRenderer<PlumeSpriteRendererProperties>(version, "SpriteRenderer", true);
    const ObjectHandle meshRenderer =
        scene.NewRenderer<PlumeMeshRendererProperties>(version, "MeshRenderer", true);
    REQUIRE((!spriteRenderer.IsNull() && !meshRenderer.IsNull()));
    // 메시 원소 셋: Found(scale (2, −1, 0.5)), 빈 참조(경계 0), 다른 Found(scale 1 — LastLow·
    // LastHigh). 세 원소의 경계가 모두 달라 clamp 양 끝을 가려낸다.
    const ObjectHandle found = scene.New<StaticMesh>(scene.holder, "Found");
    const ObjectHandle last = scene.New<StaticMesh>(scene.holder, "Last");
    REQUIRE((!found.IsNull() && !last.IsNull()));
    REQUIRE(scene.AddMesh(meshRenderer, found, Vec3d(FoundScale[0], FoundScale[1], FoundScale[2])));
    REQUIRE(scene.AddMesh(meshRenderer, ObjectHandle{}, Vec3d(1.0, 1.0, 1.0)));
    REQUIRE(scene.AddMesh(meshRenderer, last, Vec3d(1.0, 1.0, 1.0)));
    constexpr int32 MeshCount = 3;
    PlumeMeshBoundsResult foundResult;
    foundResult.status = PlumeMeshBoundsStatus::Found;
    foundResult.box = Box<double>(Vec3d(FoundLow[0], FoundLow[1], FoundLow[2]),
                                  Vec3d(FoundHigh[0], FoundHigh[1], FoundHigh[2]));
    PlumeMeshBoundsResult lastResult;
    lastResult.status = PlumeMeshBoundsStatus::Found;
    lastResult.box = Box<double>(Vec3d(LastLow[0], LastLow[1], LastLow[2]),
                                 Vec3d(LastHigh[0], LastHigh[1], LastHigh[2]));
    const FixedLookup::Entry entries[] = {{found, foundResult}, {last, lastResult}};
    const FixedLookup lookup(entries);
    const ObjectHandle spritePort = scene.New<SpriteRendererInfoPort>(scene.holder, "Sprite");
    const ObjectHandle meshPort = scene.New<MeshRendererInfoPort>(scene.holder, "Mesh");
    const ObjectHandle emptyMeshPort = scene.New<MeshRendererInfoPort>(scene.holder, "EmptyMesh");
    const ObjectHandle emptySpritePort =
        scene.New<SpriteRendererInfoPort>(scene.holder, "EmptySprite");
    REQUIRE(scene.SetRef(spritePort, &SpriteRendererInfoPort::spriteRenderer, spriteRenderer));
    REQUIRE(scene.SetRef(meshPort, &MeshRendererInfoPort::meshRenderer, meshRenderer));
    SpriteRendererInfoPort* sprite = scene.At<SpriteRendererInfoPort>(spritePort);
    MeshRendererInfoPort* mesh = scene.At<MeshRendererInfoPort>(meshPort);
    MeshRendererInfoPort* emptyMesh = scene.At<MeshRendererInfoPort>(emptyMeshPort);
    SpriteRendererInfoPort* emptySprite = scene.At<SpriteRendererInfoPort>(emptySpritePort);
    REQUIRE(
        (sprite != nullptr && mesh != nullptr && emptyMesh != nullptr && emptySprite != nullptr));
    PlumePortRuntimeSource source = scene.Source();
    source.meshBounds = &lookup;
    auto spriteRuntime = sprite->MakeRuntime(source);
    auto meshRuntime = mesh->MakeRuntime(source);
    auto emptyRuntime = emptyMesh->MakeRuntime(source);
    auto emptySpriteRuntime = emptySprite->MakeRuntime(source);
    REQUIRE((spriteRuntime.IsOk() && meshRuntime.IsOk() && emptyRuntime.IsOk() &&
             emptySpriteRuntime.IsOk()));

    // 결합: 이름·판·성분 수가 맞으면 성공, 판·specifier·성분 수·이름이 다르면 NotFound다.
    const PlumePortBindInfo spriteGood[] = {
        Info("IsValid", SpriteVersion, 0, ScalarOutputs),
        Info("GetSourceMode", SpriteVersion, 0, ScalarOutputs),
        Info("GetAlignment", SpriteVersion, 0, ScalarOutputs),
        Info("GetFacingMode", SpriteVersion, 0, ScalarOutputs),
        Info("GetSubUVDetails", SpriteVersion, 0, SubUvOutputs)};
    const PlumePortBindInfo meshGood[] = {
        Info("GetNumMeshes", MeshVersion, 0, ScalarOutputs),
        Info("GetMeshLocalBounds", MeshVersion, BoundsInputs, BoundsOutputs),
        Info("GetSubUVDetails", MeshVersion, 0, SubUvOutputs)};
    const struct {
        const PlumePortRuntime* runtime;
        Span<const PlumePortBindInfo> infos;
    } cases[] = {{spriteRuntime.Value().Get(), Span<const PlumePortBindInfo>(spriteGood)},
                 {meshRuntime.Value().Get(), Span<const PlumePortBindInfo>(meshGood)}};
    for (const auto& item : cases) {
        for (const PlumePortBindInfo& info : item.infos) {
            CHECK(item.runtime->Bind(info, nullptr).IsOk());
            PlumePortBindInfo wrongVersion = info;
            wrongVersion.functionVersion = OtherFunctionVersion;
            PlumeCompiledSpecifierData specifier(TestAllocator());
            PlumePortBindInfo withSpecifier = info;
            withSpecifier.specifiers = Span<const PlumeCompiledSpecifierData>(&specifier, 1);
            PlumePortBindInfo extraInput = info;
            extraInput.inputCount = info.inputCount + 1;
            PlumePortBindInfo extraOutput = info;
            extraOutput.outputCount = info.outputCount + 1;
            PlumePortBindInfo wrongName = info;
            wrongName.function = OtherFunction;
            for (const PlumePortBindInfo* wrong :
                 {&wrongVersion, &withSpecifier, &extraInput, &extraOutput, &wrongName}) {
                auto bound = item.runtime->Bind(*wrong, nullptr);
                CHECK((!bound && bound.Error() == ErrorCode::NotFound));
            }
        }
    }

    // Sprite 판 0 서술의 Mesh 판 결합(판 1이 아닌 GetSubUVDetails)은 NotFound다.
    auto spriteVersionOnMesh =
        meshRuntime.Value()->Bind(Info("GetSubUVDetails", SpriteVersion, 0, SubUvOutputs), nullptr);
    CHECK((!spriteVersionOnMesh && spriteVersionOnMesh.Error() == ErrorCode::NotFound));

    // 행 여럿 실행: Sprite 다섯 함수(기본값 렌더러 — bool은 VM 표현, 참 = 모든 bit).
    const bool oneInt[] = {true};
    const bool subUvKinds[] = {true, false, false};
    {
        CallRun run;
        auto bound = spriteRuntime.Value()->Bind(spriteGood[0], nullptr);
        REQUIRE(bound.IsOk());
        REQUIRE(RunCall(bound.Value(), "IsValid", oneInt, {}, nullptr, SetupRows, run));
        for (int32 row = 0; row < SetupRows; ++row) {
            CHECK(run.ints[0][row] == VmTrue);
        }
    }

    const int32 spriteEnums[] = {static_cast<int32>(PlumeRendererSourceMode::Particles),
                                 static_cast<int32>(PlumeSpriteAlignment::Automatic),
                                 static_cast<int32>(PlumeSpriteFacing::Automatic)};
    for (usize function = FirstEnumFunction; function <= LastEnumFunction; ++function) {
        CallRun run;
        auto bound = spriteRuntime.Value()->Bind(spriteGood[function], nullptr);
        REQUIRE(bound.IsOk());
        REQUIRE(RunCall(bound.Value(), spriteGood[function].function, oneInt, {}, nullptr,
                        SetupRows, run));
        for (int32 row = 0; row < SetupRows; ++row) {
            CHECK(run.ints[0][row] == spriteEnums[function - FirstEnumFunction]);
        }
    }

    for (const PlumePortRuntime* runtime :
         {spriteRuntime.Value().Get(), meshRuntime.Value().Get()}) {
        const uint32 version = runtime == spriteRuntime.Value().Get() ? SpriteVersion : MeshVersion;
        CallRun run;
        auto bound = runtime->Bind(Info("GetSubUVDetails", version, 0, SubUvOutputs), nullptr);
        REQUIRE(bound.IsOk());
        REQUIRE(RunCall(bound.Value(), "GetSubUVDetails", subUvKinds, {}, nullptr, SetupRows, run));
        for (int32 row = 0; row < SetupRows; ++row) {
            CHECK(run.ints[0][row] == VmTrue);
            CHECK((run.floats[1][row] == 1.0f && run.floats[2][row] == 1.0f));
        }
    }

    // 빈 참조: Sprite IsValid는 거짓(VM 표현 0), Mesh GetSubUVDetails는 렌더러 기본값(BlendEnabled
    // 참, 크기 (1, 1)).
    {
        CallRun run;
        auto bound = emptySpriteRuntime.Value()->Bind(spriteGood[0], nullptr);
        REQUIRE(bound.IsOk());
        REQUIRE(RunCall(bound.Value(), "IsValid", oneInt, {}, nullptr, SetupRows, run));
        for (int32 row = 0; row < SetupRows; ++row) {
            CHECK(run.ints[0][row] == VmFalse);
        }
    }

    {
        CallRun run;
        auto bound = emptyRuntime.Value()->Bind(
            Info("GetSubUVDetails", MeshVersion, 0, SubUvOutputs), nullptr);
        REQUIRE(bound.IsOk());
        REQUIRE(RunCall(bound.Value(), "GetSubUVDetails", subUvKinds, {}, nullptr, SetupRows, run));
        for (int32 row = 0; row < SetupRows; ++row) {
            CHECK(run.ints[0][row] == VmTrue);
            CHECK((run.floats[1][row] == 1.0f && run.floats[2][row] == 1.0f));
        }
    }

    // GetNumMeshes: 원소 수(빈 참조 원소 포함), 빈 포트는 0.
    {
        CallRun run;
        auto bound = meshRuntime.Value()->Bind(meshGood[0], nullptr);
        REQUIRE(bound.IsOk());
        REQUIRE(RunCall(bound.Value(), "GetNumMeshes", oneInt, {}, nullptr, SetupRows, run));
        CallRun emptyRun;
        auto emptyBound = emptyRuntime.Value()->Bind(meshGood[0], nullptr);
        REQUIRE(emptyBound.IsOk());
        REQUIRE(
            RunCall(emptyBound.Value(), "GetNumMeshes", oneInt, {}, nullptr, SetupRows, emptyRun));
        for (int32 row = 0; row < SetupRows; ++row) {
            CHECK(run.ints[0][row] == MeshCount);
            CHECK(emptyRun.ints[0][row] == 0);
        }
    }

    // GetMeshLocalBounds: 행마다 index를 clamp(−3 → 0, N + 5 → N − 1), 크기는 최대 − 최소, 상수
    // 레지스터 index는 모든 행이 같은 원소, 메시 0개면 0 셋.
    const bool boundsKinds[BoundsOutputs] = {};
    {
        const int32 indices[] = {-3, 0, 1, MeshCount + 5};
        // 손으로 구한 행별 기대 경계다(원소 0 = Scaled, 1 = 0 상자, 2 = Last).
        const float* const wantLow[] = {ScaledLow, ScaledLow, ZeroBox, LastLowFloat};
        const float* const wantHigh[] = {ScaledHigh, ScaledHigh, ZeroBox, LastHighFloat};
        CallRun run;
        auto bound = meshRuntime.Value()->Bind(meshGood[1], nullptr);
        REQUIRE(bound.IsOk());
        REQUIRE(RunCall(bound.Value(), "GetMeshLocalBounds", boundsKinds, indices, nullptr,
                        SetupRows, run));
        for (int32 row = 0; row < SetupRows; ++row) {
            for (uint32 axis = 0; axis < Axes; ++axis) {
                CHECK(run.floats[axis][row] == wantLow[row][axis]);
                CHECK(run.floats[Axes + axis][row] == wantHigh[row][axis]);
                CHECK(run.floats[2 * Axes + axis][row] == wantHigh[row][axis] - wantLow[row][axis]);
            }
        }

        CHECK(run.floats[0][0] == ScaledLow[0]);
        CHECK(run.floats[2 * Axes + 1][0] == ScaledHigh[1] - ScaledLow[1]);
        constexpr int32 constantIndex = 0;
        CallRun constantRun;
        REQUIRE(RunCall(bound.Value(), "GetMeshLocalBounds", boundsKinds, {}, &constantIndex,
                        SetupRows, constantRun));
        for (int32 row = 0; row < SetupRows; ++row) {
            for (uint32 axis = 0; axis < Axes; ++axis) {
                CHECK(constantRun.floats[axis][row] == ScaledLow[axis]);
                CHECK(constantRun.floats[Axes + axis][row] == ScaledHigh[axis]);
            }
        }

        CallRun emptyRun;
        auto emptyBound = emptyRuntime.Value()->Bind(meshGood[1], nullptr);
        REQUIRE(emptyBound.IsOk());
        REQUIRE(RunCall(emptyBound.Value(), "GetMeshLocalBounds", boundsKinds, indices, nullptr,
                        SetupRows, emptyRun));
        for (int32 row = 0; row < SetupRows; ++row) {
            for (uint32 output = 0; output < BoundsOutputs; ++output) {
                CHECK(emptyRun.floats[output][row] == 0.0f);
            }
        }
    }

    // 같음: 참조 handle이 같으면 같다(둘 다 빔 포함).
    MeshRendererInfoPort* otherMesh =
        scene.At<MeshRendererInfoPort>(scene.New<MeshRendererInfoPort>(scene.holder, "OtherMesh"));
    REQUIRE(otherMesh != nullptr);
    CHECK(otherMesh->Equals(*emptyMesh));
    CHECK(!otherMesh->Equals(*mesh));
    const ObjectHandle otherSpritePort =
        scene.New<SpriteRendererInfoPort>(scene.holder, "OtherSprite");
    SpriteRendererInfoPort* otherSprite = scene.At<SpriteRendererInfoPort>(otherSpritePort);
    REQUIRE(otherSprite != nullptr);
    CHECK(!otherSprite->Equals(*sprite));

    // 복사: 같은 Registry는 참조를 옮긴다(Equals 참).
    ObjectRegistry& registry = scene.Registry();
    REQUIRE(PlumeCopyPort(registry, registry.OwnerAccess(), spritePort, otherSpritePort).IsOk());
    otherSprite = scene.At<SpriteRendererInfoPort>(otherSpritePort);
    sprite = scene.At<SpriteRendererInfoPort>(spritePort);
    REQUIRE((otherSprite != nullptr && sprite != nullptr));
    CHECK(otherSprite->spriteRenderer.Handle() == spriteRenderer);
    CHECK(otherSprite->Equals(*sprite));

    // 두 Registry 사이 복사: 빈 참조는 성공, 비지 않은 참조는 Unsupported다(9.10.7절).
    ObjectRegistry& target = *scene.env.target;
    auto targetPackage = NewPackage(target, target.OwnerAccess(),
                                    asset_test::FixedId(RendererPackageId), PackageKind::Editor);
    REQUIRE(targetPackage.IsOk());
    const ObjectHandle targetHolder = asset_test::Make<Asset>(target, TypeIdOf<PlumeEmitter>(),
                                                              targetPackage.Value().Handle(), "");
    REQUIRE(!targetHolder.IsNull());
    const ObjectHandle targetMesh =
        asset_test::Make<Object>(target, TypeIdOf<MeshRendererInfoPort>(), targetHolder, "Mesh");
    const ObjectHandle targetSprite = asset_test::Make<Object>(
        target, TypeIdOf<SpriteRendererInfoPort>(), targetHolder, "Sprite");
    REQUIRE((!targetMesh.IsNull() && !targetSprite.IsNull()));
    const PlumePortCopyTarget toMesh{target, target.OwnerAccess(), targetMesh, nullptr};
    const PlumePortCopyTarget toSprite{target, target.OwnerAccess(), targetSprite, nullptr};
    CHECK(
        PlumeCopyPort(PlumePortCopySource{registry, registry.OwnerAccess(), emptyMeshPort}, toMesh)
            .IsOk());
    auto meshCopied =
        PlumeCopyPort(PlumePortCopySource{registry, registry.OwnerAccess(), meshPort}, toMesh);
    CHECK((!meshCopied && meshCopied.Error() == ErrorCode::Unsupported));
    auto spriteCopied =
        PlumeCopyPort(PlumePortCopySource{registry, registry.OwnerAccess(), spritePort}, toSprite);
    CHECK((!spriteCopied && spriteCopied.Error() == ErrorCode::Unsupported));
    const MeshRendererInfoPort* copiedMesh =
        asset_test::Pointer<MeshRendererInfoPort>(target, targetMesh);
    REQUIRE(copiedMesh != nullptr);
    CHECK(copiedMesh->meshRenderer.Handle().IsNull());
    REQUIRE(target.Discard(target.OwnerAccess(), targetPackage.Value().Handle()).IsOk());
}

// GPU 포트 word가 VM 함수 출력과 같은 bit인지 본다(Docs/Design/Plume/08-Simulation/
// 08.29-Pu9g2InfoPortsGpu.ko.md 8.29.4절). GPU 함수가 하는 일(word·데이터를 그대로 옮김, MeshIndex
// clamp)을 여기서 그대로 따라 해 VM 출력과 맞댄다(배치 어긋남을 PU9h 전에 잡음).
TEST(PlumeRendererInfoPort_GpuWords) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    InfoScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle version = scene.NewVersion(scene.holder, "Version", VersionId(1));
    REQUIRE(!version.IsNull());
    const ObjectHandle spriteRenderer =
        scene.NewRenderer<PlumeSpriteRendererProperties>(version, "SpriteRenderer", true);
    const ObjectHandle meshRenderer =
        scene.NewRenderer<PlumeMeshRendererProperties>(version, "MeshRenderer", true);
    REQUIRE((!spriteRenderer.IsNull() && !meshRenderer.IsNull()));
    REQUIRE(scene.With<PlumeSpriteRendererProperties>(
        spriteRenderer, [](PlumeSpriteRendererProperties& value) noexcept {
            value.sourceMode = PlumeRendererSourceMode::Emitter;
            value.alignment = PlumeSpriteAlignment::VelocityAligned;
            value.facing = PlumeSpriteFacing::FaceCameraPlane;
            value.subImageBlend = false;
            value.subImageSize = Vec2d(ChangedSubImageX, ChangedSubImageY);
            return true;
        }));
    const ObjectHandle found = scene.New<StaticMesh>(scene.holder, "Found");
    const ObjectHandle last = scene.New<StaticMesh>(scene.holder, "Last");
    REQUIRE((!found.IsNull() && !last.IsNull()));
    REQUIRE(scene.AddMesh(meshRenderer, found, Vec3d(FoundScale[0], FoundScale[1], FoundScale[2])));
    REQUIRE(scene.AddMesh(meshRenderer, ObjectHandle{}, Vec3d(1.0, 1.0, 1.0)));
    REQUIRE(scene.AddMesh(meshRenderer, last, Vec3d(1.0, 1.0, 1.0)));
    constexpr uint32 MeshCount = 3;
    PlumeMeshBoundsResult foundResult;
    foundResult.status = PlumeMeshBoundsStatus::Found;
    foundResult.box = Box<double>(Vec3d(FoundLow[0], FoundLow[1], FoundLow[2]),
                                  Vec3d(FoundHigh[0], FoundHigh[1], FoundHigh[2]));
    PlumeMeshBoundsResult lastResult;
    lastResult.status = PlumeMeshBoundsStatus::Found;
    lastResult.box = Box<double>(Vec3d(LastLow[0], LastLow[1], LastLow[2]),
                                 Vec3d(LastHigh[0], LastHigh[1], LastHigh[2]));
    const FixedLookup::Entry entries[] = {{found, foundResult}, {last, lastResult}};
    const FixedLookup lookup(entries);
    const ObjectHandle spritePort = scene.New<SpriteRendererInfoPort>(scene.holder, "Sprite");
    const ObjectHandle meshPort = scene.New<MeshRendererInfoPort>(scene.holder, "Mesh");
    const ObjectHandle emptyMeshPort = scene.New<MeshRendererInfoPort>(scene.holder, "EmptyMesh");
    REQUIRE(scene.SetRef(spritePort, &SpriteRendererInfoPort::spriteRenderer, spriteRenderer));
    REQUIRE(scene.SetRef(meshPort, &MeshRendererInfoPort::meshRenderer, meshRenderer));
    SpriteRendererInfoPort* sprite = scene.At<SpriteRendererInfoPort>(spritePort);
    MeshRendererInfoPort* mesh = scene.At<MeshRendererInfoPort>(meshPort);
    MeshRendererInfoPort* emptyMesh = scene.At<MeshRendererInfoPort>(emptyMeshPort);
    REQUIRE((sprite != nullptr && mesh != nullptr && emptyMesh != nullptr));
    PlumePortRuntimeSource source = scene.Source();
    source.meshBounds = &lookup;
    auto spriteRuntime = sprite->MakeRuntime(source);
    auto meshRuntime = mesh->MakeRuntime(source);
    auto emptyRuntime = emptyMesh->MakeRuntime(source);
    REQUIRE((spriteRuntime.IsOk() && meshRuntime.IsOk() && emptyRuntime.IsOk()));
    const bool oneInt[] = {true};
    const bool subUvKinds[] = {true, false, false};

    // sprite: word 일곱, 포트 데이터 없음.
    {
        uint32 words[SpriteGpuWords] = {};
        Array<uint32> data(TestAllocator());
        REQUIRE(spriteRuntime.Value()->WriteGpuWords(nullptr, Span<uint32>(words), data));
        CHECK(data.IsEmpty());
        const struct {
            StringView function;
            uint32 word;
        } scalars[] = {
            {"IsValid", 3}, {"GetSourceMode", 4}, {"GetAlignment", 5}, {"GetFacingMode", 6}};
        for (const auto& scalar : scalars) {
            CallRun run;
            auto bound = spriteRuntime.Value()->Bind(
                Info(scalar.function, SpriteVersion, 0, ScalarOutputs), nullptr);
            REQUIRE(bound.IsOk());
            REQUIRE(RunCall(bound.Value(), scalar.function, oneInt, {}, nullptr, 1, run));
            CHECK(static_cast<uint32>(run.ints[0][0]) == words[scalar.word]);
        }

        CallRun run;
        auto bound = spriteRuntime.Value()->Bind(
            Info("GetSubUVDetails", SpriteVersion, 0, SubUvOutputs), nullptr);
        REQUIRE(bound.IsOk());
        REQUIRE(RunCall(bound.Value(), "GetSubUVDetails", subUvKinds, {}, nullptr, 1, run));
        CHECK(static_cast<uint32>(run.ints[0][0]) == words[0]);
        CHECK(platform::BitCast<uint32>(run.floats[1][0]) == words[1]);
        CHECK(platform::BitCast<uint32>(run.floats[2][0]) == words[2]);
        // 바꾼 값이 실제로 실렸다(기본값과 다름).
        CHECK(words[0] == 0u);
        CHECK(words[3] == static_cast<uint32>(VmTrue));
        CHECK(words[4] == static_cast<uint32>(PlumeRendererSourceMode::Emitter));
    }

    // mesh: 이미 든 data 뒤에 메시마다 여섯, word 다섯. MeshIndex 행마다 clamp한 자리가 VM과 같다.
    for (const PlumePortRuntime* runtime :
         {meshRuntime.Value().Get(), emptyRuntime.Value().Get()}) {
        const uint32 count = runtime == meshRuntime.Value().Get() ? MeshCount : 0;
        constexpr uint32 Earlier = 5;
        uint32 words[MeshGpuWords] = {};
        Array<uint32> data(TestAllocator());
        for (uint32 index = 0; index < Earlier; ++index) {
            REQUIRE(data.TryPushBack(index));
        }

        REQUIRE(runtime->WriteGpuWords(nullptr, Span<uint32>(words), data));
        CHECK(words[3] == count);
        CHECK(words[4] == Earlier);
        CHECK(data.Size() == Earlier + count * MeshDataFloats);
        {
            CallRun run;
            auto bound =
                runtime->Bind(Info("GetNumMeshes", MeshVersion, 0, ScalarOutputs), nullptr);
            REQUIRE(bound.IsOk());
            REQUIRE(RunCall(bound.Value(), "GetNumMeshes", oneInt, {}, nullptr, 1, run));
            CHECK(static_cast<uint32>(run.ints[0][0]) == words[3]);
        }

        {
            CallRun run;
            auto bound =
                runtime->Bind(Info("GetSubUVDetails", MeshVersion, 0, SubUvOutputs), nullptr);
            REQUIRE(bound.IsOk());
            REQUIRE(RunCall(bound.Value(), "GetSubUVDetails", subUvKinds, {}, nullptr, 1, run));
            CHECK(static_cast<uint32>(run.ints[0][0]) == words[0]);
            CHECK(platform::BitCast<uint32>(run.floats[1][0]) == words[1]);
            CHECK(platform::BitCast<uint32>(run.floats[2][0]) == words[2]);
        }

        const bool floats[BoundsOutputs] = {};
        CallRun run;
        auto bound = runtime->Bind(
            Info("GetMeshLocalBounds", MeshVersion, BoundsInputs, BoundsOutputs), nullptr);
        REQUIRE(bound.IsOk());
        REQUIRE(RunCall(bound.Value(), "GetMeshLocalBounds", floats,
                        Span<const int32>(GpuMeshIndices), nullptr, GpuIndexRows, run));
        for (int32 row = 0; row < GpuIndexRows; ++row) {
            // GPU 함수와 같은 계산이다(08.29.2절).
            uint32 expected[BoundsOutputs] = {};
            if (words[3] != 0) {
                const int32 lastIndex = static_cast<int32>(words[3]) - 1;
                const int32 index = GpuMeshIndices[row] < 0           ? 0
                                    : GpuMeshIndices[row] > lastIndex ? lastIndex
                                                                      : GpuMeshIndices[row];
                const uint32 start = words[4] + static_cast<uint32>(index) * MeshDataFloats;
                for (uint32 axis = 0; axis < Axes; ++axis) {
                    expected[axis] = data[start + axis];
                    expected[Axes + axis] = data[start + Axes + axis];
                    const float size = platform::BitCast<float>(data[start + Axes + axis]) -
                                       platform::BitCast<float>(data[start + axis]);
                    expected[2 * Axes + axis] = platform::BitCast<uint32>(size);
                }
            }

            for (uint32 output = 0; output < BoundsOutputs; ++output) {
                CHECK(platform::BitCast<uint32>(run.floats[output][row]) == expected[output]);
            }
        }
    }

    // 길이가 서술과 다르면 InvalidArgument와 Error다.
    uint32 wrong[SpriteGpuWords + 1] = {};
    Array<uint32> data(TestAllocator());
    auto spriteWrong = spriteRuntime.Value()->WriteGpuWords(nullptr, Span<uint32>(wrong), data);
    CHECK((!spriteWrong && spriteWrong.Error() == ErrorCode::InvalidArgument));
    auto meshWrong =
        meshRuntime.Value()->WriteGpuWords(nullptr, Span<uint32>(wrong, SpriteGpuWords), data);
    CHECK((!meshWrong && meshWrong.Error() == ErrorCode::InvalidArgument));
    CHECK(data.IsEmpty());
    CHECK(logs.CountWith(LogLevel::Error, SpriteWordsError, "Count=8;Words=7;") == 1);
    CHECK(logs.CountWith(LogLevel::Error, MeshWordsError, "Count=7;Words=5;") == 1);
}

TEST(PlumeRendererInfoPort_InSystem) {
    InfoScene scene;
    REQUIRE(scene.ready);
    // 시스템: slot 0(이미터 A 노출 판 V0), slot 1(이미터 B 판 지정), slot 2(꺼짐, 이미터 C).
    const ObjectHandle system = scene.NewAsset(SystemPackageId, TypeIdOf<PlumeSystem>());
    const ObjectHandle emitterA = scene.NewAsset(EmitterPackageId, TypeIdOf<PlumeEmitter>());
    const ObjectHandle emitterB = scene.NewAsset(SecondEmitterPackageId, TypeIdOf<PlumeEmitter>());
    const ObjectHandle emitterC =
        scene.NewAsset(DisabledEmitterPackageId, TypeIdOf<PlumeEmitter>());
    const ObjectHandle otherSystem = scene.NewAsset(OtherSystemPackageId, TypeIdOf<PlumeSystem>());
    const ObjectHandle emitterD = scene.NewAsset(OtherEmitterPackageId, TypeIdOf<PlumeEmitter>());
    REQUIRE((!system.IsNull() && !emitterA.IsNull() && !emitterB.IsNull() && !emitterC.IsNull() &&
             !otherSystem.IsNull() && !emitterD.IsNull()));
    const ObjectHandle a0 = scene.NewVersion(emitterA, "V0", VersionId(10));
    const ObjectHandle a1 = scene.NewVersion(emitterA, "V1", VersionId(11));
    const ObjectHandle b0 = scene.NewVersion(emitterB, "V0", VersionId(20));
    const ObjectHandle c0 = scene.NewVersion(emitterC, "V0", VersionId(30));
    const ObjectHandle d0 = scene.NewVersion(emitterD, "V0", VersionId(40));
    REQUIRE((!a0.IsNull() && !a1.IsNull() && !b0.IsNull() && !c0.IsNull() && !d0.IsNull()));
    REQUIRE(scene.With<PlumeEmitter>(emitterA, [](PlumeEmitter& value) noexcept {
        value.exposedVersion = VersionId(10);
        return true;
    }));
    const ObjectHandle inA0 = scene.NewRenderer<PlumeSpriteRendererProperties>(a0, "R", true);
    const ObjectHandle inA1 = scene.NewRenderer<PlumeSpriteRendererProperties>(a1, "R", true);
    const ObjectHandle inB0 = scene.NewRenderer<PlumeMeshRendererProperties>(b0, "R", true);
    const ObjectHandle inC0 = scene.NewRenderer<PlumeSpriteRendererProperties>(c0, "R", true);
    const ObjectHandle inD0 = scene.NewRenderer<PlumeSpriteRendererProperties>(d0, "R", true);
    REQUIRE(
        (!inA0.IsNull() && !inA1.IsNull() && !inB0.IsNull() && !inC0.IsNull() && !inD0.IsNull()));
    REQUIRE(scene.AddSlot(system, emitterA, Guid{}, true));
    REQUIRE(scene.AddSlot(system, emitterB, VersionId(20), true));
    REQUIRE(scene.AddSlot(system, emitterC, VersionId(30), false));
    REQUIRE(scene.AddSlot(otherSystem, emitterD, VersionId(40), true));
    ObjectRegistry& registry = scene.Registry();
    const ObjectAccessContext access = scene.Access();
    const auto inside = [&](ObjectHandle owner, ObjectHandle renderer) noexcept {
        auto result = PlumeRendererInSystem(registry, access, owner, renderer);
        return result.IsOk() && result.Value();
    };
    const auto outside = [&](ObjectHandle owner, ObjectHandle renderer) noexcept {
        auto result = PlumeRendererInSystem(registry, access, owner, renderer);
        return result.IsOk() && !result.Value();
    };

    // 활성 slot의 고른 판(노출 판·지정 판)은 참, 고르지 않은 판·꺼진 slot·다른 시스템은 거짓.
    CHECK(inside(system, inA0));
    CHECK(inside(system, inB0));
    CHECK(outside(system, inA1));
    CHECK(outside(system, inC0));
    CHECK(outside(system, inD0));
    CHECK(inside(otherSystem, inD0));
    // 오류: null InvalidArgument, 시스템이 아님 TypeMismatch.
    CHECK(PlumeRendererInSystem(registry, access, ObjectHandle{}, inA0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(PlumeRendererInSystem(registry, access, system, ObjectHandle{}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(PlumeRendererInSystem(registry, access, emitterA, inA0).Error() ==
          ErrorCode::TypeMismatch);
}

TEST(PlumeRendererInfoPort_Issues) {
    InfoScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle system = scene.NewAsset(SystemPackageId, TypeIdOf<PlumeSystem>());
    const ObjectHandle emitter = scene.NewAsset(EmitterPackageId, TypeIdOf<PlumeEmitter>());
    REQUIRE((!system.IsNull() && !emitter.IsNull()));
    const ObjectHandle v0 = scene.NewVersion(emitter, "V0", VersionId(10));
    const ObjectHandle v1 = scene.NewVersion(emitter, "V1", VersionId(11));
    REQUIRE((!v0.IsNull() && !v1.IsNull()));
    REQUIRE(scene.AddSlot(system, emitter, VersionId(10), true));
    const ObjectHandle good = scene.NewRenderer<PlumeSpriteRendererProperties>(v0, "Good", true);
    const ObjectHandle goodMesh = scene.NewRenderer<PlumeMeshRendererProperties>(v0, "Mesh", true);
    const ObjectHandle disabled =
        scene.NewRenderer<PlumeSpriteRendererProperties>(v0, "Disabled", true);
    const ObjectHandle orphan =
        scene.NewRenderer<PlumeSpriteRendererProperties>(v0, "Orphan", false);
    const ObjectHandle disabledOrphan =
        scene.NewRenderer<PlumeSpriteRendererProperties>(v0, "DisabledOrphan", false);
    const ObjectHandle otherVersion =
        scene.NewRenderer<PlumeSpriteRendererProperties>(v1, "Other", true);
    // Outer가 이미터 판이 아닌 렌더러(이미터 바로 아래)도 고아다.
    const ObjectHandle loose = scene.New<PlumeSpriteRendererProperties>(emitter, "Loose");
    const ObjectHandle doomed =
        scene.NewRenderer<PlumeSpriteRendererProperties>(v0, "Doomed", false);
    REQUIRE((!good.IsNull() && !goodMesh.IsNull() && !disabled.IsNull() && !orphan.IsNull() &&
             !disabledOrphan.IsNull() && !otherVersion.IsNull() && !loose.IsNull() &&
             !doomed.IsNull()));
    for (const ObjectHandle off : {disabled, disabledOrphan}) {
        REQUIRE(scene.With<PlumeSpriteRendererProperties>(
            off, [](PlumeSpriteRendererProperties& value) noexcept {
                value.enabled = false;
                return true;
            }));
    }

    ObjectRegistry& registry = scene.Registry();
    const ObjectAccessContext access = scene.Access();
    // renderer를 가리키는 sprite 포트 하나를 만든다(null이면 빈 참조).
    usize made = 0;
    bool portsMade = true;
    const auto spritePort = [&](ObjectHandle renderer) noexcept {
        char name[] = "Port0";
        name[PortNameSuffix] = static_cast<char>('A' + made++);
        const ObjectHandle port = scene.New<SpriteRendererInfoPort>(emitter, name);
        portsMade = portsMade && !port.IsNull() &&
                    (renderer.IsNull() ||
                     scene.SetRef(port, &SpriteRendererInfoPort::spriteRenderer, renderer));
        return port;
    };
    // port 문제(system이 null이면 시스템 판정 없음)가 kind 하나인지, 없는지(wanted null) 본다.
    // 포트 문제 모으기(PU8h — 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.3절)도 같은 kind를 낸다.
    const auto issueIs = [&](ObjectHandle port, ObjectHandle owner,
                             const PlumeRendererInfoIssueKind* wanted) noexcept {
        Array<PlumeRendererInfoIssue> issues(TestAllocator());
        if (!PlumeRendererInfoIssues(registry, access, port, owner, issues)) {
            return false;
        }

#if ROCKS_WITH_EDITOR_DATA
        Array<PlumePortIssue> collected(TestAllocator());
        const PlumePortIssueContext context{.registry = registry,
                                            .access = access,
                                            .port = port,
                                            .system = owner,
                                            .compiled = nullptr,
                                            .source = PlumePortIssueNoSource};
        if (!PlumeCollectPortIssues(context, collected) || collected.Size() != issues.Size() ||
            (wanted != nullptr &&
             (collected[0].kind != static_cast<uint32>(*wanted) || !collected[0].detail.IsEmpty() ||
              PlumePortRegistry::FindIssueKind(collected[0].portType, collected[0].kind) ==
                  nullptr))) {
            return false;
        }
#endif

        return wanted == nullptr ? issues.IsEmpty()
                                 : (issues.Size() == 1 && issues[0].kind == *wanted);
    };
    using Kind = PlumeRendererInfoIssueKind;
    const Kind noRenderer = Kind::NoRenderer;
    const Kind broken = Kind::BrokenReference;
    const Kind off = Kind::RendererDisabled;
    const Kind orphaned = Kind::RendererOrphaned;
    const Kind outsideSystem = Kind::RendererOutsideSystem;

    // 다섯 kind: 빈 참조는 시스템이 있어도 NoRenderer만, 꺼짐·고아가 함께면 꺼짐만.
    const ObjectHandle emptyPort = spritePort(ObjectHandle{});
    CHECK(issueIs(emptyPort, system, &noRenderer));
    CHECK(issueIs(emptyPort, ObjectHandle{}, &noRenderer));
    const ObjectHandle doomedPort = spritePort(doomed);
    REQUIRE(registry.Discard(access, doomed).IsOk());
    CHECK(issueIs(doomedPort, system, &broken));
    CHECK(issueIs(spritePort(disabled), system, &off));
    CHECK(issueIs(spritePort(disabledOrphan), system, &off));
    CHECK(issueIs(spritePort(orphan), system, &orphaned));
    CHECK(issueIs(spritePort(loose), ObjectHandle{}, &orphaned));
    // 다른 판의 렌더러는 고아가 아니다(자기 판 목록에 있다). 시스템이 있으면 시스템 밖, 없으면
    // 문제 없음.
    const ObjectHandle otherPort = spritePort(otherVersion);
    CHECK(issueIs(otherPort, system, &outsideSystem));
    CHECK(issueIs(otherPort, ObjectHandle{}, nullptr));
    // 정상(Sprite·Mesh 포트)은 빈 목록이다.
    CHECK(issueIs(spritePort(good), system, nullptr));
    const ObjectHandle meshPort = scene.New<MeshRendererInfoPort>(emitter, "MeshPort");
    REQUIRE(scene.SetRef(meshPort, &MeshRendererInfoPort::meshRenderer, goodMesh));
    CHECK(issueIs(meshPort, system, nullptr));

    // 오류: port null InvalidArgument, 다른 class TypeMismatch, system이 시스템이 아님
    // TypeMismatch.
    Array<PlumeRendererInfoIssue> issues(TestAllocator());
    CHECK(PlumeRendererInfoIssues(registry, access, ObjectHandle{}, system, issues).Error() ==
          ErrorCode::InvalidArgument);
    const ObjectHandle notInfo = scene.New<EmitterPropertiesPort>(emitter, "Properties");
    REQUIRE(!notInfo.IsNull());
    CHECK(PlumeRendererInfoIssues(registry, access, notInfo, system, issues).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(PlumeRendererInfoIssues(registry, access, spritePort(good), emitter, issues).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(issues.IsEmpty());
    CHECK(portsMade);

#if ROCKS_WITH_EDITOR_DATA
    // 고침(UE 둘): 꺼짐은 렌더러를 켜고, 고아는 포트 참조를 비운다(Sprite·Mesh 포트 각자 칸).
    const auto fixOf = [&](ObjectHandle port, PlumeRendererInfoIssueKind kind) noexcept {
        auto type =
            PlumePortRegistry::FindByObjectType(registry.AcquireType(access, port).Value().Id());
        const PlumePortIssueKindDesc* desc =
            type ? PlumePortRegistry::FindIssueKind(type.Value(), static_cast<uint32>(kind))
                 : nullptr;
        return desc != nullptr ? desc->fix : nullptr;
    };
    const PlumePortIssue unused(TestAllocator());
    const ObjectHandle offPort = spritePort(disabled);
    const PlumePortIssueFixFunction enable = fixOf(offPort, off);
    REQUIRE(enable != nullptr);
    const PlumePortIssueContext offContext{.registry = registry,
                                           .access = access,
                                           .port = offPort,
                                           .system = system,
                                           .compiled = nullptr,
                                           .source = PlumePortIssueNoSource};
    REQUIRE(enable(offContext, unused));
    CHECK(scene.At<PlumeSpriteRendererProperties>(disabled)->enabled);
    CHECK(issueIs(offPort, system, nullptr));
    const ObjectHandle orphanPort = spritePort(orphan);
    const PlumePortIssueFixFunction clear = fixOf(orphanPort, orphaned);
    REQUIRE(clear != nullptr);
    REQUIRE(clear(PlumePortIssueContext{.registry = registry,
                                        .access = access,
                                        .port = orphanPort,
                                        .system = system,
                                        .compiled = nullptr,
                                        .source = PlumePortIssueNoSource},
                  unused));
    CHECK(issueIs(orphanPort, system, &noRenderer));
    const ObjectHandle meshOrphan = scene.New<MeshRendererInfoPort>(emitter, "MeshOrphan");
    const ObjectHandle orphanMesh =
        scene.NewRenderer<PlumeMeshRendererProperties>(v0, "OrphanMesh", false);
    REQUIRE(scene.SetRef(meshOrphan, &MeshRendererInfoPort::meshRenderer, orphanMesh));
    CHECK(issueIs(meshOrphan, system, &orphaned));
    const PlumePortIssueFixFunction clearMesh = fixOf(meshOrphan, orphaned);
    REQUIRE((clearMesh != nullptr && clearMesh != clear));
    REQUIRE(clearMesh(PlumePortIssueContext{.registry = registry,
                                            .access = access,
                                            .port = meshOrphan,
                                            .system = system,
                                            .compiled = nullptr,
                                            .source = PlumePortIssueNoSource},
                      unused));
    CHECK(issueIs(meshOrphan, system, &noRenderer));
    // 다른 종류는 고침이 없다. 비운 포트의 꺼짐 고침은 NotFound다.
    CHECK(fixOf(offPort, noRenderer) == nullptr);
    CHECK(enable(PlumePortIssueContext{.registry = registry,
                                       .access = access,
                                       .port = orphanPort,
                                       .system = system,
                                       .compiled = nullptr,
                                       .source = PlumePortIssueNoSource},
                 unused)
              .Error() == ErrorCode::NotFound);
#endif
}

} // namespace plume_renderer_info_port_tests_file
