#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <EnginePlume/SkeletalMeshPort.generated.h>
#include <EnginePlume/SkeletalMeshPort.h>
#include <Meta/EditorMetadata.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortCallUpgrade.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/PoseableMeshComponent.generated.h>
#include <WorldIntegration/Components/PoseableMeshComponent.h>

#include "../Private/SkeletalMeshPortInstanceData.h"
#include "../Private/SkeletalMeshPortNames.h"
#include "../Private/SkeletalMeshPortRuntime.h"
#include "EnginePlumeEffectFixture.h"

// SkeletalMeshPort 등록·판 올리기·결합·포트 객체 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절 "등록·결합·판"): 서술 함수 58개의 UE 차례·판·
// flag·설명 key, 결합하는 함수 성분 수(UE 서명에서 옮긴 값 — 결합 테이블과 따로 적어 대조), 판 1–3
// 이름 표, 결합(서술 함수 모두 — PU8g4d로 UV 찾기 둘까지), Equals·복사의 모든 칸, 실행
// 사본(태그·제외 뼈), 로드 의존. 함수 값은 EnginePlumeSkeletalMeshBoneTests.cpp·SurfaceTests.cpp가
// 본다.
namespace engine_plume_skeletal_mesh_port_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;
namespace names = rocks::skeletal_mesh_port;

constexpr usize FunctionCount = 58;
constexpr uint32 NextVersion = 12;
constexpr StringView FunctionKeyPrefix = "Plume.SkeletalMeshPort.";

// UE GetFunctionsInternal 차례다(NiagaraDataInterfaceSkeletalMesh.cpp — 기타, 삼각형, 정점, 뼈 차례
// — 9.21.3절).
constexpr StringView ExpectedNames[FunctionCount] = {
    "GetPreSkinnedLocalBounds",
    "RandomTriCoord",
    "IsValidTriCoord",
    "GetTriangleData",
    "GetTriangleIndices",
    "GetSkinnedTriangleData",
    "GetSkinnedTriangleDataWS",
    "GetSkinnedTriangleDataInterpolated",
    "GetSkinnedTriangleDataWSInterpolated",
    "GetSkinnedTriangleVertexData",
    "GetSkinnedTriangleVertexDataWS",
    "GetSkinnedTriangleVertexDataInterpolated",
    "GetSkinnedTriangleVertexDataWSInterpolated",
    "GetTriColor",
    "GetTriUV",
    "GetTriCoordVertices",
    "RandomTriangle",
    "GetTriangleCount",
    "RandomFilteredTriangle",
    "GetFilteredTriangleCount",
    "GetFilteredTriangle",
    "GetTriangleCoordAtUV",
    "GetTriangleCoordInAabb",
    "GetVertexData",
    "GetSkinnedVertexData",
    "GetSkinnedVertexDataWS",
    "GetSkinnedVertexDataInterpolated",
    "GetSkinnedVertexDataInterpolatedWS",
    "GetVertexColor",
    "GetVertexUV",
    "IsValidVertex",
    "RandomVertex",
    "GetVertexCount",
    "IsValidFilteredVertex",
    "RandomFilteredVertex",
    "GetFilteredVertexCount",
    "GetFilteredVertex",
    "GetSkinnedBoneData",
    "GetSkinnedBoneDataWS",
    "GetSkinnedBoneDataInterpolated",
    "GetSkinnedBoneDataWSInterpolated",
    "IsValidBone",
    "RandomBone",
    "GetBoneCount",
    "GetParentBone",
    "RandomFilteredBone",
    "GetFilteredBoneCount",
    "GetFilteredBone",
    "RandomUnfilteredBone",
    "GetUnfilteredBoneCount",
    "GetUnfilteredBone",
    "RandomFilteredSocket",
    "GetFilteredSocketCount",
    "GetFilteredSocket",
    "GetFilteredSocketTransform",
    "RandomFilteredSocketOrBone",
    "GetFilteredSocketOrBoneCount",
    "GetFilteredSocketOrBone",
};

// 결합하는 함수의 UE 서명 성분 수다(int·bool 1, RandInfo 3, position·vec3 3, quat·color 4,
// vec2 2, MeshTriCoordinate 4). 서술 함수 모두다(PU8g4d — UV 찾기 둘까지).
struct BoundShape {
    StringView name;
    uint32 inputs;
    uint32 outputs;
};

constexpr BoundShape BoundShapes[] = {
    {"GetPreSkinnedLocalBounds", 0, 15},
    {"GetSkinnedBoneData", 1, 13},
    {"GetSkinnedBoneDataWS", 1, 13},
    {"GetSkinnedBoneDataInterpolated", 2, 13},
    {"GetSkinnedBoneDataWSInterpolated", 2, 13},
    {"IsValidBone", 1, 1},
    {"RandomBone", 3, 1},
    {"GetBoneCount", 0, 1},
    {"GetParentBone", 1, 1},
    {"RandomFilteredBone", 3, 1},
    {"GetFilteredBoneCount", 0, 1},
    {"GetFilteredBone", 1, 1},
    {"RandomUnfilteredBone", 3, 1},
    {"GetUnfilteredBoneCount", 0, 1},
    {"GetUnfilteredBone", 1, 1},
    {"RandomFilteredSocket", 3, 1},
    {"GetFilteredSocketCount", 0, 1},
    {"GetFilteredSocket", 1, 1},
    {"GetFilteredSocketTransform", 2, 10},
    {"RandomFilteredSocketOrBone", 3, 1},
    {"GetFilteredSocketOrBoneCount", 0, 1},
    {"GetFilteredSocketOrBone", 1, 1},
    {"RandomTriCoord", 3, 4},
    {"IsValidTriCoord", 4, 1},
    {"GetTriangleData", 4, 12},
    {"GetTriangleIndices", 1, 3},
    {"GetSkinnedTriangleData", 4, 15},
    {"GetSkinnedTriangleDataWS", 4, 15},
    {"GetSkinnedTriangleDataInterpolated", 5, 15},
    {"GetSkinnedTriangleDataWSInterpolated", 5, 15},
    {"GetSkinnedTriangleVertexData", 1, 45},
    {"GetSkinnedTriangleVertexDataWS", 1, 45},
    {"GetSkinnedTriangleVertexDataInterpolated", 2, 45},
    {"GetSkinnedTriangleVertexDataWSInterpolated", 2, 45},
    {"GetTriColor", 4, 4},
    {"GetTriUV", 5, 2},
    {"GetTriCoordVertices", 1, 3},
    {"RandomTriangle", 3, 4},
    {"GetTriangleCount", 0, 1},
    {"RandomFilteredTriangle", 3, 4},
    {"GetFilteredTriangleCount", 0, 1},
    {"GetFilteredTriangle", 4, 4},
    {"GetVertexData", 1, 12},
    {"GetSkinnedVertexData", 1, 15},
    {"GetSkinnedVertexDataWS", 1, 15},
    {"GetSkinnedVertexDataInterpolated", 2, 15},
    {"GetSkinnedVertexDataInterpolatedWS", 2, 15},
    {"GetVertexColor", 1, 4},
    {"GetVertexUV", 2, 2},
    {"IsValidVertex", 1, 1},
    {"RandomVertex", 3, 1},
    {"GetVertexCount", 0, 1},
    {"IsValidFilteredVertex", 1, 1},
    {"RandomFilteredVertex", 3, 1},
    {"GetFilteredVertexCount", 0, 1},
    {"GetFilteredVertex", 1, 1},
    {"GetTriangleCoordAtUV", 4, 5},
    {"GetTriangleCoordInAabb", 5, 5},
};

const BoundShape* FindBoundShape(StringView name) noexcept {
    for (const BoundShape& shape : BoundShapes) {
        if (shape.name == name) {
            return &shape;
        }
    }

    return nullptr;
}

struct Rename {
    StringView from;
    StringView to;
    uint32 below;
};

// UE UpgradeFunctionCall(NiagaraDataInterfaceSkeletalMesh.cpp 3377–3440) 이름 표다: 판 < 1 표,
// 판 < 2 RandomVertex, 판 < 3 GetFilteredSocketBone. RandomFilteredSocketBone은 판 0 표를 거친다.
constexpr Rename Renames[] = {
    {"RandomSpecificBone", "RandomFilteredBone", 1},
    {"GetSpecificBoneCount", "GetFilteredBoneCount", 1},
    {"GetSpecificBone", "GetFilteredBone", 1},
    {"RandomSpecificSocketBone", "RandomFilteredSocket", 1},
    {"GetSpecificSocketCount", "GetFilteredSocketCount", 1},
    {"GetSpecificSocketTransform", "GetFilteredSocketTransform", 1},
    {"GetSpecificSocketBone", "GetFilteredSocket", 1},
    {"RandomFilteredSocketBone", "RandomFilteredSocket", 1},
    {"RandomVertex", "RandomFilteredVertex", 2},
    {"GetFilteredSocketBone", "GetFilteredSocket", 3},
};

Allocator& TestPortAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

const PlumePortClassDesc* SkeletalMeshDesc(PlumeTypeId& type) noexcept {
    plume_hand_test::Need(RegisterEnginePlumePorts().IsOk(),
                          "Plume engine ports were not registered");
    auto found = PlumeTypeRegistry::Find(names::Type);
    plume_hand_test::Need(static_cast<bool>(found), "SkeletalMeshPort type is missing");
    type = found.Value();
    return PlumePortRegistry::Find(type);
}

// 인자 목록의 VM 성분 수다(타입 layout의 float·int 칸 수 합). 모르는 타입이면 큰 값.
uint32 Components(Span<const PlumePortArgument> arguments) noexcept {
    uint32 total = 0;
    for (const PlumePortArgument& argument : arguments) {
        auto type = PlumeTypeRegistry::Find(argument.type);
        const PlumeTypeLayout* layout = type ? PlumeTypeRegistry::Layout(type.Value()) : nullptr;
        if (layout == nullptr) {
            return 1000;
        }

        total += static_cast<uint32>(layout->floatOffsets.Size() + layout->int32Offsets.Size());
    }

    return total;
}

bool StartsWithRandom(StringView name) noexcept {
    return name.StartsWith("Random");
}

#if ROCKS_WITH_EDITOR_DATA
// 이름이 name인 칸의 편집 메타다(없으면 null — 편집 메타는 에디터 데이터 빌드에만 있다).
const FieldEditorMeta* PortFieldEditor(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<SkeletalMeshPort>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.editor;
        }
    }

    return nullptr;
}

// 편집 메타의 EnableIf 글이다(메타가 없으면 빈 글).
StringView PortEnableIf(StringView name) noexcept {
    const FieldEditorMeta* editor = PortFieldEditor(name);
    return editor != nullptr
               ? StringView(editor->enableIf.text.Data(), editor->enableIf.text.Size())
               : StringView();
}
#endif

// 등록: 타입·객체 class 대응, 서술 칸(멤버 핀·인스턴스 크기·실행 flag 셋), 함수 58개의 차례·판·
// 대상·flag(Random* 전부 UsesRandomCounter)·설명 key, 뼈·소켓·bounds 성분 수.
TEST(EnginePlumeSkeletalMeshPort_Registration) {
    PlumeTypeId type;
    const PlumePortClassDesc* desc = SkeletalMeshDesc(type);
    REQUIRE(desc != nullptr);
    auto byObject = PlumePortRegistry::FindByObjectType(TypeIdOf<SkeletalMeshPort>());
    REQUIRE(byObject);
    CHECK(byObject.Value() == type);
    CHECK(desc->memberPinName == "SkeletalMesh");
    CHECK(desc->instanceDataSize == sizeof(SkeletalMeshPortInstanceData));
    CHECK(desc->targets == PlumePortTargets::Cpu);
    CHECK(desc->runtime == (PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::RefreshInPlace |
                            PlumePortRuntimeFlags::TickGroups));
    CHECK(desc->classFlags == PlumePortClassFlags::None);
    REQUIRE(desc->upgrade != nullptr);
    REQUIRE(desc->functions.Size() == FunctionCount);

    usize shapes = 0;
    for (usize index = 0; index < FunctionCount; ++index) {
        const PlumePortFunction& function = desc->functions[index];
        CHECK(function.name == ExpectedNames[index]);
        CHECK(function.version == 11u);
        CHECK(function.targets == PlumePortTargets::Cpu);
        CHECK(function.specifiers.IsEmpty());
        CHECK(function.roles == 0u);
        const PlumePortFunctionFlags flags =
            StartsWithRandom(function.name)
                ? PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter
                : PlumePortFunctionFlags::Member;
        CHECK(function.flags == flags);
        CHECK(function.description.key.StartsWith(FunctionKeyPrefix));
        CHECK(function.description.key.EndsWith(function.name));
        CHECK(!function.description.source.IsEmpty());
        if (const BoundShape* shape = FindBoundShape(function.name)) {
            CHECK(Components(function.inputs) == shape->inputs);
            CHECK(Components(function.outputs) == shape->outputs);
            ++shapes;
        }
    }

    CHECK(shapes == sizeof(BoundShapes) / sizeof(BoundShapes[0]));
}

// 판 올리기: 판마다 이름 표(그 판 아래에서만), 서술에 있는 판 < 11 호출은 참(이름 그대로 — 예:
// 판 10 GetVertexCount), 모르는 이름은 거짓, 판 11 이상은 거짓. 핀 rename·specifier는 쓰지 않는다.
TEST(EnginePlumeSkeletalMeshPort_Upgrade) {
    PlumeTypeId type;
    const PlumePortClassDesc* desc = SkeletalMeshDesc(type);
    REQUIRE(desc != nullptr);
    Array<PlumePortSpecifierValue> specifiers(TestPortAllocator());
    NamePool pool(TestPortAllocator());
    REQUIRE(pool.Initialize());

    for (const Rename& rename : Renames) {
        for (uint32 version = 0; version < names::FunctionVersion; ++version) {
            PlumePortCallUpgrade edit(TestPortAllocator(), specifiers, pool);
            auto upgraded = desc->upgrade(rename.from, version, edit);
            REQUIRE(upgraded);
            const bool renamed = version < rename.below;
            // 옛 이름은 서술에 없다 — 이름을 바꾸지 못한 판은 거짓이다(RandomVertex만 지금 이름).
            const bool described = renamed || rename.from == names::RandomVertex;
            CHECK(upgraded.Value() == described);
            CHECK(edit.renamedTo == (renamed ? rename.to : StringView()));
            CHECK(edit.renames.IsEmpty());
        }
    }

    // 판 0 RandomVertex는 RandomFilteredVertex, 판 0 RandomFilteredSocketBone은
    // RandomFilteredSocket(표 한 번)이다.
    {
        PlumePortCallUpgrade edit(TestPortAllocator(), specifiers, pool);
        REQUIRE(desc->upgrade("RandomVertex", 0, edit));
        CHECK(edit.renamedTo == names::RandomFilteredVertex);
    }

    for (const StringView unknown : {StringView("GetTriPosition"), StringView("NoSuchCall")}) {
        PlumePortCallUpgrade edit(TestPortAllocator(), specifiers, pool);
        auto upgraded = desc->upgrade(unknown, 0, edit);
        REQUIRE(upgraded);
        CHECK(!upgraded.Value());
    }

    for (const PlumePortFunction& function : desc->functions) {
        for (uint32 version = 3; version <= NextVersion; ++version) {
            PlumePortCallUpgrade edit(TestPortAllocator(), specifiers, pool);
            auto upgraded = desc->upgrade(function.name, version, edit);
            REQUIRE(upgraded);
            CHECK(upgraded.Value() == (version < names::FunctionVersion));
            CHECK(edit.renamedTo.IsEmpty());
            CHECK(edit.renames.IsEmpty());
        }
    }

    CHECK(specifiers.IsEmpty());
}

// 결합: 뼈·소켓·bounds·삼각형·정점 함수는 서술 성분 수로 되고 성분·판·specifier가 어긋나면
// NotFound다. 서술 함수가 모두 결합한다(PU8g4d — UV 찾기 둘까지). 서술에 없는 이름은 NotFound다.
TEST(EnginePlumeSkeletalMeshPort_Bind) {
    PlumeTypeId type;
    const PlumePortClassDesc* desc = SkeletalMeshDesc(type);
    REQUIRE(desc != nullptr);
    SkeletalMeshPortSettings settings(TestPortAllocator());
    const SkeletalMeshPortRuntime runtime(TestPortAllocator(), Move(settings));
    alignas(16) uint8 storage[sizeof(SkeletalMeshPortInstanceData)] = {};
    const auto bind = [&](StringView function, uint32 inputs, uint32 outputs,
                          uint32 version = names::FunctionVersion,
                          Span<const PlumeCompiledSpecifierData> specifiers = {}) noexcept {
        PlumePortBindInfo info;
        info.function = function;
        info.functionVersion = version;
        info.specifiers = specifiers;
        info.inputCount = inputs;
        info.outputCount = outputs;
        return runtime.Bind(info, storage);
    };
    const auto notFound = [](const Result<PlumeVmBoundExternal>& bound) noexcept {
        return !bound && bound.Error() == ErrorCode::NotFound;
    };

    PlumeCompiledSpecifierData specifier(TestPortAllocator());
    REQUIRE((specifier.key.TryAppend("Other") && specifier.value.TryAppend("Value")));
    usize bound = 0;
    for (const PlumePortFunction& function : desc->functions) {
        const uint32 inputs = Components(function.inputs);
        const uint32 outputs = Components(function.outputs);
        if (FindBoundShape(function.name) == nullptr) {
            CHECK(notFound(bind(function.name, inputs, outputs)));
            continue;
        }

        auto made = bind(function.name, inputs, outputs);
        REQUIRE(made);
        CHECK(made.Value().function != nullptr);
        CHECK(made.Value().userData == storage);
        CHECK(notFound(bind(function.name, inputs + 1, outputs)));
        CHECK(notFound(bind(function.name, inputs, outputs + 1)));
        CHECK(notFound(bind(function.name, inputs, outputs, names::FunctionVersion - 1)));
        CHECK(notFound(bind(function.name, inputs, outputs, NextVersion)));
        CHECK(notFound(bind(function.name, inputs, outputs, names::FunctionVersion,
                            Span<const PlumeCompiledSpecifierData>(&specifier, 1))));
        ++bound;
    }

    CHECK(bound == sizeof(BoundShapes) / sizeof(BoundShapes[0]));
    CHECK(bound == desc->functions.Size());
    CHECK(notFound(bind("GetTriPosition", 4, 3)));
}

// 포트 객체: 기본값(UE 기본값 — excludeBoneName은 None, PUD381), 칸 하나씩 바꾸면 같지 않음, 복사
// 뒤 같음, 실행 사본(태그 None → 검사 없음, 제외 뼈는 토글이 켜졌을 때만), 이름표 없음 오류.
TEST(EnginePlumeSkeletalMeshPort_Object) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    ObjectRegistry& registry = fixture.world->Objects();
    auto first =
        registry.NewObject<SkeletalMeshPort>(fixture.world->Access(), TypeIdOf<SkeletalMeshPort>());
    auto second =
        registry.NewObject<SkeletalMeshPort>(fixture.world->Access(), TypeIdOf<SkeletalMeshPort>());
    REQUIRE((first && second));
    RootRef<SkeletalMeshPort> firstRoot = Move(first.Value());
    RootRef<SkeletalMeshPort> secondRoot = Move(second.Value());
    const auto portOf = [&](ObjectHandle handle) noexcept -> SkeletalMeshPort* {
        auto writable = registry.ResolveForWrite<SkeletalMeshPort>(fixture.world->Access(), handle);
        if (!writable) {
            return nullptr;
        }

        auto pointer = writable.Value().Get();
        return pointer ? pointer.Value() : nullptr;
    };

    SkeletalMeshPort* port = portOf(firstRoot.Handle());
    SkeletalMeshPort* other = portOf(secondRoot.Handle());
    REQUIRE((port != nullptr && other != nullptr));
    CHECK(port->sourceMode == PlumeSkeletalMeshSourceMode::Default);
    CHECK(port->defaultMesh.IsNull());
    CHECK(port->sourceActor.IsNull());
    CHECK(port->componentTags.IsEmpty());
    CHECK(port->optionalComponentClass.IsNull());
    CHECK(port->meshUserParameter.name.IsNone());
    CHECK(port->skinningMode == PlumeSkeletalMeshSkinningMode::SkinOnTheFly);
    CHECK(port->samplingRegions.IsEmpty());
    CHECK(port->wholeMeshLod == -1);
    CHECK(port->filteredBones.IsEmpty());
    CHECK(port->filteredSockets.IsEmpty());
    CHECK(port->excludeBoneName.IsNone());
    CHECK(!port->excludeBone);
    CHECK(port->uvSetIndex == 0);
    CHECK(port->requireCurrentFrameData);
    CHECK(port->readDeformedGeometry);
    CHECK(port->SourceComponent().IsNull());
    CHECK(port->Equals(*other));

    auto hero = registry.Names()->TryIntern("Hero");
    auto parameter = registry.Names()->TryIntern("User.Body");
    REQUIRE((hero && parameter));
    const ObjectHandle component = secondRoot.Handle();
    const AssetId meshAsset{Guid{0x534b454c4d455348ull, 7}};

    using Change = void (*)(SkeletalMeshPort&, Name, Name, ObjectHandle, AssetId);
    const Change changes[] = {
        [](SkeletalMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.sourceMode = PlumeSkeletalMeshSourceMode::ChildrenOnly;
        },
        [](SkeletalMeshPort& value, Name, Name, ObjectHandle, AssetId asset) noexcept {
            plume_hand_test::Need(value.defaultMesh.TryAssign(asset, StringView()).IsOk(),
                                  "default mesh was not set");
        },
#if ROCKS_WITH_EDITOR_DATA
        [](SkeletalMeshPort& value, Name, Name, ObjectHandle, AssetId asset) noexcept {
            plume_hand_test::Need(value.previewMesh.TryAssign(asset, "Body").IsOk(),
                                  "preview mesh was not set");
        },
#endif
        [](SkeletalMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.sourceActor.entity = Guid{0x41435430ull, 1};
        },
        [](SkeletalMeshPort& value, Name tag, Name, ObjectHandle, AssetId) noexcept {
            plume_hand_test::Need(value.componentTags.TryPushBack(tag).IsOk(), "tag was not added");
        },
        [](SkeletalMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.optionalComponentClass =
                ClassRef<SkinnedMeshComponent>(TypeIdOf<PoseableMeshComponent>());
        },
        [](SkeletalMeshPort& value, Name, Name user, ObjectHandle, AssetId) noexcept {
            value.meshUserParameter.name = user;
        },
        [](SkeletalMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.skinningMode = PlumeSkeletalMeshSkinningMode::PreSkin;
        },
        [](SkeletalMeshPort& value, Name tag, Name, ObjectHandle, AssetId) noexcept {
            plume_hand_test::Need(value.samplingRegions.TryPushBack(tag).IsOk(),
                                  "region was not added");
        },
        [](SkeletalMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.wholeMeshLod = 2;
        },
        [](SkeletalMeshPort& value, Name tag, Name, ObjectHandle, AssetId) noexcept {
            plume_hand_test::Need(value.filteredBones.TryPushBack(tag).IsOk(),
                                  "bone was not added");
        },
        [](SkeletalMeshPort& value, Name tag, Name, ObjectHandle, AssetId) noexcept {
            plume_hand_test::Need(value.filteredSockets.TryPushBack(tag).IsOk(),
                                  "socket was not added");
        },
        [](SkeletalMeshPort& value, Name tag, Name, ObjectHandle, AssetId) noexcept {
            value.excludeBoneName = tag;
        },
        [](SkeletalMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.excludeBone = true;
        },
        [](SkeletalMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.uvSetIndex = 1;
        },
        [](SkeletalMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.requireCurrentFrameData = false;
        },
        [](SkeletalMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.readDeformedGeometry = false;
        },
        [](SkeletalMeshPort& value, Name, Name, ObjectHandle source, AssetId) noexcept {
            value.SetSourceComponent(source);
        },
    };

    for (const Change change : changes) {
        port = portOf(firstRoot.Handle());
        REQUIRE(port != nullptr);
        change(*port, hero.Value(), parameter.Value(), component, meshAsset);
        other = portOf(secondRoot.Handle());
        REQUIRE(other != nullptr);
        CHECK(!port->Equals(*other));
        CHECK(!other->Equals(*port));
        REQUIRE(PlumeCopyPort(registry, fixture.world->Access(), firstRoot.Handle(),
                              secondRoot.Handle()));
        port = portOf(firstRoot.Handle());
        other = portOf(secondRoot.Handle());
        REQUIRE((port != nullptr && other != nullptr));
        CHECK(port->Equals(*other));
    }

    other = portOf(secondRoot.Handle());
    REQUIRE(other != nullptr);
    CHECK(other->sourceMode == PlumeSkeletalMeshSourceMode::ChildrenOnly);
    CHECK(other->defaultMesh.asset == meshAsset);
    CHECK(other->componentTags.Size() == 1);
    CHECK(other->filteredBones.Size() == 1);
    CHECK(other->excludeBone);
    CHECK(other->SourceComponent() == component);

    PlumePortRuntimeSource source;
    source.registry = &registry;
    auto made = other->MakeRuntime(source);
    REQUIRE(made);
    REQUIRE(made.Value() != nullptr);
    const SkeletalMeshPortSettings& settings =
        static_cast<const SkeletalMeshPortRuntime&>(*made.Value()).Settings();
    CHECK(!settings.anyTag);
    REQUIRE(settings.componentTags.Size() == 1);
    CHECK(settings.componentTags[0].View() == "Hero");
    CHECK(settings.meshParameter.View() == "User.Body");
    CHECK(settings.excludeBoneName.View() == "Hero");
    CHECK(settings.componentClass.Id() == TypeIdOf<PoseableMeshComponent>());
    CHECK(settings.skinningMode == PlumeSkeletalMeshSkinningMode::PreSkin);
    CHECK(settings.wholeMeshLod == 2);
    CHECK(settings.sourceComponent == component);

    // 태그 칸에 None이 있으면 태그 검사가 없다. 제외 뼈 토글이 꺼지면 이름을 옮기지 않는다.
    port = portOf(firstRoot.Handle());
    REQUIRE(port != nullptr);
    REQUIRE(port->componentTags.TryPushBack(Name{}));
    port->excludeBone = false;
    auto relaxed = port->MakeRuntime(source);
    REQUIRE(relaxed);
    const SkeletalMeshPortSettings& relaxedSettings =
        static_cast<const SkeletalMeshPortRuntime&>(*relaxed.Value()).Settings();
    CHECK(relaxedSettings.anyTag);
    CHECK(relaxedSettings.componentTags.IsEmpty());
    CHECK(relaxedSettings.excludeBoneName.IsEmpty());

    // 이름 칸을 읽을 Registry가 없으면 InvalidArgument다.
    auto withoutNames = other->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(!withoutNames);
    CHECK(withoutNames.Error() == ErrorCode::InvalidArgument);
}

#if ROCKS_WITH_EDITOR_DATA
// 편집 조건(9.21.9절 — UE CanEditChange 2590–2606·EditCondition): 기본 메시는
// Default·DefaultMeshOnly, 소스 Actor는 Default·Source에서만 편집하고, 제외 뼈 이름은 인라인 토글을
// 따른다. 그 밖 모드 칸은 조건이 없다(UE도 막지 않는다).
TEST(EnginePlumeSkeletalMeshPort_EditConditions) {
    CHECK(PortEnableIf("defaultMesh") ==
          StringView("sourceMode == PlumeSkeletalMeshSourceMode::Default || "
                     "sourceMode == PlumeSkeletalMeshSourceMode::DefaultMeshOnly"));
    CHECK(PortEnableIf("sourceActor") ==
          StringView("sourceMode == PlumeSkeletalMeshSourceMode::Default || "
                     "sourceMode == PlumeSkeletalMeshSourceMode::Source"));
    CHECK(PortEnableIf("excludeBoneName") == StringView("excludeBone"));
    for (const StringView name : {StringView("sourceMode"), StringView("componentTags"),
                                  StringView("optionalComponentClass"),
                                  StringView("meshUserParameter"), StringView("samplingRegions")}) {
        REQUIRE(PortFieldEditor(name) != nullptr);
        CHECK(PortEnableIf(name).IsEmpty());
    }

    const FieldEditorMeta* actor = PortFieldEditor("sourceActor");
    REQUIRE(actor != nullptr);
    CHECK(!actor->enableIf.ops.IsEmpty());
}
#endif

// 로드 의존: Default·DefaultMeshOnly이고 기본 메시가 있을 때만 그 메시 하나(경로 그대로)다.
TEST(EnginePlumeSkeletalMeshPort_LoadDependencies) {
    SkeletalMeshPort port(TestPortAllocator());
    const AssetId meshAsset{Guid{0x534b454c4d455348ull, 9}};
    Array<SoftObjectRef<Object>> out(TestPortAllocator());
    REQUIRE(port.CollectLoadDependencies(out));
    CHECK(out.IsEmpty());
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(port.previewMesh.TryAssign(meshAsset, StringView()));
    REQUIRE(port.CollectLoadDependencies(out));
    CHECK(out.IsEmpty());
#endif
    REQUIRE(port.defaultMesh.TryAssign(meshAsset, "Body"));
    const PlumeSkeletalMeshSourceMode modes[] = {
        PlumeSkeletalMeshSourceMode::Default, PlumeSkeletalMeshSourceMode::Source,
        PlumeSkeletalMeshSourceMode::AttachParent, PlumeSkeletalMeshSourceMode::DefaultMeshOnly,
        PlumeSkeletalMeshSourceMode::ChildrenOnly};
    for (const PlumeSkeletalMeshSourceMode mode : modes) {
        out.Clear();
        port.sourceMode = mode;
        REQUIRE(port.CollectLoadDependencies(out));
        const bool usesDefault = mode == PlumeSkeletalMeshSourceMode::Default ||
                                 mode == PlumeSkeletalMeshSourceMode::DefaultMeshOnly;
        REQUIRE(out.Size() == (usesDefault ? 1u : 0u));
        if (usesDefault) {
            CHECK(out[0].asset == meshAsset);
            CHECK(out[0].objectPath.View() == "Body");
        }
    }
}

} // namespace engine_plume_skeletal_mesh_port_tests_file
