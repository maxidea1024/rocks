#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Mesh/Common/MeshReductionSettings.generated.h>
#include <Mesh/Common/MeshSectionInfo.generated.h>
#include <Mesh/Common/MeshUvDensity.generated.h>
#include <Mesh/Common/VirtualGeometrySettings.generated.h>
#include <Mesh/MeshBuildSettings.generated.h>
#include <ReflectionText/TextJson.h>
#include <UnrealExchange/ExchangeStaticMesh.h>
#include <UnrealExchange/ExchangeStaticMeshSettings.h>

#include "ExchangeCollision.h"
#include "ExchangeMeshCommon.h"

// 교환 정적 메시 → 정적 메시 임포트 명세 변환이다(Docs/Design/UnrealExchange 5.5절 1–9번).

namespace rocks {

namespace exchange_static_mesh {

using namespace exchange_detail;
using SettingRow = ExchangeStaticMeshSettingRow;

// 표에 없는 자리다(LodMeshes).
constexpr uint32 NoMesh = NumericLimits<uint32>::Max();
// UE FMeshSectionInfoMap 키 = LODIndex << 16 | SectionIndex(StaticMesh.cpp GetMeshMaterialKey)다.
constexpr uint32 SectionKeyShift = 16;
constexpr uint64 SectionKeyMask = 0xffff;
// UE profile 이름 NAME_None과 그것이 뜻하는 Custom이다.
constexpr StringView NoneProfileName = "None";
constexpr StringView CustomProfileName = "Custom";
// UE ECollisionTraceFlag 값 이름(CollisionComplexity 순서)이다.
constexpr StringView TraceFlagNames[] = {"CTF_UseDefault", "CTF_UseSimpleAndComplex",
                                         "CTF_UseSimpleAsComplex", "CTF_UseComplexAsSimple"};

} // namespace exchange_static_mesh

// ExchangeStaticMesh::Build의 단계들이다(private 상태에 쓴다).
struct ExchangeStaticMeshBuilder : exchange_detail::ExchangeMeshContext {
    ExchangeStaticMesh& mesh;
    const ExchangeStaticMeshInput& input;
    // 모든 기록에서 NFC로 바뀐 이름 수다.
    uint64 normalized = 0;

    // 설정 덤프를 표로 번역해 mesh.translated_에 둔다(경고는 mesh.warnings_ 뒤).
    Result<void> Translate() noexcept {
        return ExchangeMeshContext::Translate(input.asset->settings,
                                              ExchangeStaticMeshSettingRows(),
                                              ExchangeClass::StaticMesh, mesh.translated_);
    }

    // 기록 하나를 적재해 mesh.meshes_ 번호를 index에 둔다.
    Result<void> LoadRecord(JsonValue record, uint64 lod, uint32& index) noexcept {
        auto made = mesh.meshes_.TryEmplaceBack(allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        uint64 changed = 0;
        if (auto loaded = LoadExchangeMeshSource(*input.asset, input.blobs, record, names,
                                                 *made.Value(), changed, failure);
            !loaded) {
            failure.detail = lod;
            return loaded;
        }

        normalized += changed;
        index = static_cast<uint32>(mesh.meshes_.Size() - 1);
        return Result<void>::Success();
    }

    // LOD마다 설정·원본이다(5.5절 2·3번).
    Result<void> ReadLods() noexcept {
        using namespace exchange_static_mesh;
        const JsonValue models = Member(mesh.translated_.Root(), "SourceModels");
        const JsonValue dumpModels = Member(input.asset->settings, "SourceModels");
        const JsonValue lods = Member(input.asset->data, "lods");
        if (!models.IsArray() || !dumpModels.IsArray() || !lods.IsArray() ||
            models.Size() != lods.Size() || dumpModels.Size() != lods.Size()) {
            return Corrupt(0);
        }

        for (usize index = 0; index < lods.Size(); ++index) {
            const JsonValue model = models.At(index);
            const JsonValue lod = lods.At(index);
            StaticMeshImportLod entry;
            if (auto read = ImportValue(Member(model, "BuildSettings"), entry.build, index);
                !read) {
                return read;
            }

            if (auto read = ImportValue(Member(model, "ReductionSettings"), entry.reduction, index);
                !read) {
                return read;
            }

            if (!OptFloat(Member(Member(model, "ScreenSize"), "defaultValue"), entry.screenSize)) {
                return Corrupt(index);
            }

            bool hasSource = false;
            bool generated = false;
            if (!ReadBool(Member(lod, "hasSource"), hasSource) ||
                !ReadBool(Member(lod, "generated"), generated)) {
                return Corrupt(index);
            }

            ExchangeStaticMesh::LodMeshes meshes;
            const bool unreal = input.normals == ExchangeMeshNormals::Unreal;
            if (hasSource) {
                // 원본이 있다는 LOD에 기록이 없으면 플러그인 진단(MeshSourceUnavailable)이 이미
                // 문서를 막았다 — 여기 오면 형식 위반이다.
                const JsonValue record = Member(lod, unreal ? "prepared" : "source");
                if (!record.IsObject()) {
                    return Corrupt(index);
                }

                if (auto loaded = LoadRecord(record, index, meshes.source); !loaded) {
                    return loaded;
                }

                if (unreal) {
                    // UE가 계산한 값이다(5.3절) — 원래 플래그는 ImportRecord 원본(에셋 JSON)에
                    // 남는다.
                    const JsonValue prepared = Member(lod, "preparedBuild");
                    entry.build.recomputeNormals = false;
                    entry.build.recomputeTangents = false;
                    entry.build.generateLightmapUVs = false;
                    if (!ReadInt32(Member(prepared, "SrcLightmapIndex"),
                                   entry.build.srcLightmapIndex) ||
                        !ReadInt32(Member(prepared, "DstLightmapIndex"),
                                   entry.build.dstLightmapIndex)) {
                        return Corrupt(index);
                    }
                }
            }

            const JsonValue baked = Member(lod, "baked");
            if (generated && baked.IsObject()) {
                if (auto loaded = LoadRecord(baked, index, meshes.baked); !loaded) {
                    return loaded;
                }
            } else if (baked.IsValid() && !baked.IsNull()) {
                return Corrupt(index);
            }

            // 거리장 대체 메시는 LOD 0 값만 에셋 칸이다(5.5절 3번).
            AssetId replacement;
            bool present = false;
            const JsonValue field = Member(Member(dumpModels.At(index), "BuildSettings"),
                                           "DistanceFieldReplacementMesh");
            if (auto read = DumpReference(field, replacement, present, index); !read) {
                return read;
            }

            if (index == 0) {
                mesh.spec_.distanceFieldReplacementMesh = replacement;
            } else if (present) {
                if (auto warned = Warn(AssetDiagnosticCode::UnsupportedSetting,
                                       static_cast<uint64>(SettingRow::SourceModels),
                                       "DistanceFieldReplacementMesh");
                    !warned) {
                    return warned;
                }
            }

            if (auto pushed = mesh.lods_.TryPushBack(entry); !pushed) {
                return pushed;
            }

            if (auto pushed = mesh.lodMeshes_.TryPushBack(meshes); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 슬롯이다(5.5절 6번).
    Result<void> ReadSlots() noexcept {
        using namespace exchange_static_mesh;
        return ExchangeMeshContext::ReadSlots(Member(mesh.translated_.Root(), "StaticMaterials"),
                                              mesh.slots_,
                                              static_cast<uint64>(SettingRow::StaticMaterials));
    }

    // 섹션 정보다(5.5절 7번 — 키를 풀어 (lod, section) 엄격 증가로 넣는다).
    Result<void> ReadSections() noexcept {
        using namespace exchange_static_mesh;
        constexpr uint64 Detail = static_cast<uint64>(SettingRow::SectionInfoMap);
        const JsonValue map = Member(mesh.translated_.Root(), "SectionInfoMap");
        const JsonValue items = Member(map, "Map");
        if ((map.IsValid() && !map.IsObject()) || !OptArray(items)) {
            return Corrupt(Detail);
        }

        for (usize index = 0; index < items.Size(); ++index) {
            const JsonValue item = items.At(index);
            uint64 key = 0;
            if (!ReadUInt(Member(item, "key"), key) || key > NumericLimits<uint32>::Max()) {
                return Corrupt(Detail);
            }

            MeshSectionInfoEntry entry;
            entry.lod = static_cast<int32>(key >> SectionKeyShift);
            entry.section = static_cast<int32>(key & SectionKeyMask);
            if (auto read = ImportValue(Member(item, "value"), entry.info, Detail); !read) {
                return read;
            }

            // 삽입 자리(UE 맵 덤프는 키 JSON byte 순이라 숫자 순과 다를 수 있다).
            usize at = mesh.sections_.Size();
            while (at > 0 && (mesh.sections_[at - 1].lod > entry.lod ||
                              (mesh.sections_[at - 1].lod == entry.lod &&
                               mesh.sections_[at - 1].section >= entry.section))) {
                if (mesh.sections_[at - 1].lod == entry.lod &&
                    mesh.sections_[at - 1].section == entry.section) {
                    return Corrupt(Detail);
                }

                --at;
            }

            if (auto inserted = mesh.sections_.TryInsert(entry, at); !inserted) {
                return inserted;
            }
        }

        return Result<void>::Success();
    }

    // 소켓이다(5.5절 8번).
    Result<void> ReadSockets() noexcept {
        using namespace exchange_static_mesh;
        constexpr uint64 Detail = static_cast<uint64>(SettingRow::Sockets);
        const JsonValue sockets = Member(mesh.translated_.Root(), "Sockets");
        if (!OptArray(sockets)) {
            return Corrupt(Detail);
        }

        for (usize index = 0; index < sockets.Size(); ++index) {
            // 같은 하위 객체를 다시 가리키는 항목({subobject}만)은 공유라 받지 않는다.
            const JsonValue properties = Member(sockets.At(index), "properties");
            StaticMeshImportSocket socket;
            socket.createdAtImport = false;
            if (!properties.IsObject() ||
                !OptString(Member(properties, "SocketName"), socket.name) ||
                !OptVector(Member(properties, "RelativeLocation"), socket.relativeLocation) ||
                !OptRotator(Member(properties, "RelativeRotation"), socket.relativeRotation) ||
                !OptVector(Member(properties, "RelativeScale"), socket.relativeScale) ||
                !OptString(Member(properties, "Tag"), socket.tag) ||
                !OptBool(Member(properties, "SocketCreatedAtImport"), socket.createdAtImport)) {
                return Corrupt(Detail);
            }

            socket.name = WithoutNone(socket.name);

            if (auto pushed = mesh.sockets_.TryPushBack(socket); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 충돌이다(5.5절 9번 — data.collision = BodySetup 덤프, null이면 없음).
    Result<void> ReadCollision() noexcept {
        using namespace exchange_static_mesh;
        const JsonValue body = Member(input.asset->data, "collision");
        if (!body.IsValid() || body.IsNull()) {
            return Result<void>::Success();
        }

        const JsonValue geometry = Member(body, "AggGeom");
        StringView trace = TraceFlagNames[0];
        if (!body.IsObject() || !OptString(Member(body, "CollisionTraceFlag"), trace) ||
            !OptBool(Member(body, "bDoubleSidedGeometry"), mesh.spec_.doubleSidedGeometry)) {
            return Corrupt(0);
        }

        const usize complexity = FindName(TraceFlagNames, trace);
        if (complexity == sizeof(TraceFlagNames) / sizeof(TraceFlagNames[0])) {
            return Corrupt(0);
        }

        mesh.spec_.complexity = static_cast<CollisionComplexity>(complexity);
        if (auto read = ReadCollisionShapes(*this, geometry, CollisionShapeDetail, mesh.collision_,
                                            mesh.convexes_);
            !read) {
            return read;
        }

        mesh.spec_.collision = &mesh.collision_;
        return ReadDefaultInstance(Member(body, "DefaultInstance"));
    }

    // 메시 기본 충돌 값이다(5.5절 9번 — DefaultInstance의 CollisionProfileName·CollisionEnabled·
    // ObjectType·CollisionResponses.ResponseArray, PhysicsModule 7.1.28절). 칸이 없으면 UStaticMesh
    // 새 BodySetup의 기본값(BlockAll·QueryAndPhysics·WorldStatic·응답 없음 — StaticMesh.cpp
    // 9541)이고, profile 이름은 읽은 그대로 적는다(UE NAME_None은 Custom과 같아 "Custom"으로 —
    // BodyInstance.cpp IsValidCollisionProfileName).
    Result<void> ReadDefaultInstance(JsonValue instance) noexcept {
        using namespace exchange_static_mesh;
        if (!instance.IsValid() || instance.IsNull()) {
            return Result<void>::Success();
        }

        StringView profile = DefaultBodyCollisionProfileName;
        const JsonValue enabled = Member(instance, "CollisionEnabled");
        const JsonValue objectType = Member(instance, "ObjectType");
        BodyCollisionDefaults& defaults = mesh.defaultCollision_;
        if (!instance.IsObject() || !OptString(Member(instance, "CollisionProfileName"), profile) ||
            !OptCollisionEnabled(enabled, defaults.collisionEnabled) ||
            !OptCollisionChannel(objectType, defaults.objectType)) {
            return Corrupt(0);
        }

        if (profile == NoneProfileName) {
            profile = CustomProfileName;
        }

        if (auto assigned = defaults.profileName.TryAssign(profile); !assigned) {
            return assigned;
        }

        return ReadChannelResponses(*this, Member(instance, "CollisionResponses"),
                                    CollisionShapeDetail, defaults.customResponses);
    }

    // 빌드할 때 메시를 미는 높이 그림이다(5.5절 4번 — UE는 Nanite 설정 안에 둔다). references에
    // 없는 텍스처는 비우고 자리는 남긴다. 번호가 슬롯이기 때문이다.
    Result<void> ReadDisplacementMaps() noexcept {
        using namespace exchange_static_mesh;
        constexpr uint64 Detail = static_cast<uint64>(SettingRow::NaniteSettings);
        const JsonValue items =
            Member(Member(input.asset->settings, "NaniteSettings"), "DisplacementMaps");
        if (!OptArray(items)) {
            return Corrupt(Detail);
        }

        for (usize index = 0; index < items.Size(); ++index) {
            const JsonValue item = items.At(index);
            StaticMeshImportDisplacementMap map;
            if (!item.IsObject() || !OptFloat(Member(item, "Magnitude"), map.magnitude) ||
                !OptFloat(Member(item, "Center"), map.center)) {
                return Corrupt(Detail);
            }

            bool present = false;
            if (auto read = DumpReference(Member(item, "Texture"), map.texture, present, Detail);
                !read) {
                return read;
            }

            if (auto pushed = mesh.displacementMaps_.TryPushBack(map); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 에셋 설정이다(5.5절 5번).
    Result<void> ReadAssetSettings() noexcept {
        using namespace exchange_static_mesh;
        const JsonValue root = mesh.translated_.Root();
        StaticMeshImportSpec& spec = mesh.spec_;
        struct Check {
            bool ok;
            SettingRow row;
        };

        const Check checks[] = {
            {OptInt32(Member(root, "LightMapResolution"), spec.lightMapResolution),
             SettingRow::LightMapResolution},
            {OptInt32(Member(root, "LightMapCoordinateIndex"), spec.lightMapCoordinateIndex),
             SettingRow::LightMapCoordinateIndex},
            {OptVector(Member(root, "PositiveBoundsExtension"), spec.positiveBoundsExtension),
             SettingRow::PositiveBoundsExtension},
            {OptVector(Member(root, "NegativeBoundsExtension"), spec.negativeBoundsExtension),
             SettingRow::NegativeBoundsExtension},
            {OptBool(Member(root, "AutoComputeLODScreenSize"), spec.autoComputeLodScreenSize),
             SettingRow::AutoComputeLodScreenSize},
            {OptString(Member(root, "LODGroup"), spec.lodGroup), SettingRow::LodGroup},
            {PerPlatformInt(Member(root, "MinLOD"), spec.minLod), SettingRow::MinLod},
            {PerPlatformInt(Member(root, "NumStreamedLODs"), spec.numStreamedLods),
             SettingRow::NumStreamedLods},
            {OptInt32(Member(root, "LODForCollision"), spec.lodForCollision),
             SettingRow::LodForCollision},
            {OptFloat(Member(root, "DistanceFieldSelfShadowBias"),
                      spec.distanceFieldSelfShadowBias),
             SettingRow::DistanceFieldSelfShadowBias},
            {OptBool(Member(root, "GenerateMeshDistanceField"), spec.generateMeshDistanceField),
             SettingRow::GenerateMeshDistanceField},
            {OptBool(Member(root, "SupportUniformlyDistributedSampling"),
                     spec.supportUniformlyDistributedSampling),
             SettingRow::SupportUniformlyDistributedSampling},
            {OptBool(Member(root, "SupportPhysicalMaterialMasks"),
                     spec.supportPhysicalMaterialMasks),
             SettingRow::SupportPhysicalMaterialMasks},
        };

        for (const Check& check : checks) {
            if (!check.ok) {
                return Corrupt(static_cast<uint64>(check.row));
            }
        }

        spec.lodGroup = WithoutNone(spec.lodGroup);
        // UE도 그릴 때 0 이상으로 자른다.
        spec.distanceFieldSelfShadowBias = math::Max(spec.distanceFieldSelfShadowBias, 0.0f);
        if (auto read = ImportValue(Member(root, "NaniteSettings"), spec.virtualGeometry,
                                    static_cast<uint64>(SettingRow::NaniteSettings));
            !read) {
            return read;
        }

        if (auto read = ReadDisplacementMaps(); !read) {
            return read;
        }

        return TranslatedReference(Member(root, "ComplexCollisionMesh"), spec.complexCollisionMesh,
                                   static_cast<uint64>(SettingRow::ComplexCollisionMesh));
    }

    // 명세의 포인터·span을 채운다(배열이 더 자라지 않은 뒤).
    void Finish() noexcept {
        for (usize index = 0; index < mesh.lods_.Size(); ++index) {
            mesh.lods_[index].source = mesh.LodSource(index);
            mesh.lods_[index].bakedSource = mesh.LodBakedSource(index);
        }

        StaticMeshImportSpec& spec = mesh.spec_;
        spec.lods = mesh.lods_.View();
        spec.slots = mesh.slots_.View();
        spec.sectionInfo = mesh.sections_.View();
        spec.sockets = mesh.sockets_.View();
        spec.convexes = mesh.convexes_.View();
        spec.displacementMaps = mesh.displacementMaps_.View();
        spec.defaultCollision = &mesh.defaultCollision_;
        spec.replaceSettingsOnReimport = true;
        // UE가 이미 적용한 라이트맵 설정을 그대로 받는다(Docs/Design/Ignis 14.7.3절).
        spec.enforceLightmapRestrictions = false;
    }
};

ExchangeStaticMesh::ExchangeStaticMesh(Allocator& allocator) noexcept
    : allocator_(&allocator), translated_(allocator), meshes_(allocator), lodMeshes_(allocator),
      lods_(allocator), slots_(allocator), sections_(allocator), sockets_(allocator),
      displacementMaps_(allocator), collision_(allocator), convexes_(allocator),
      defaultCollision_(allocator), warnings_(allocator) {
}

const MeshSource* ExchangeStaticMesh::LodSource(usize lod) const noexcept {
    if (lod >= lodMeshes_.Size() || lodMeshes_[lod].source == exchange_static_mesh::NoMesh) {
        return nullptr;
    }

    return &meshes_[lodMeshes_[lod].source];
}

const MeshSource* ExchangeStaticMesh::LodBakedSource(usize lod) const noexcept {
    if (lod >= lodMeshes_.Size() || lodMeshes_[lod].baked == exchange_static_mesh::NoMesh) {
        return nullptr;
    }

    return &meshes_[lodMeshes_[lod].baked];
}

Result<void> ExchangeStaticMesh::Build(const ExchangeStaticMeshInput& input,
                                       ExchangeMeshFailure& failure) noexcept {
    failure = ExchangeMeshFailure{};
    if (input.asset == nullptr || input.registry == nullptr || input.registry->Names() == nullptr ||
        input.asset->exchangeClass != ExchangeClass::StaticMesh ||
        input.blobs.Size() != input.asset->blobs.Size() || started_) {
        failure.code = AssetDiagnosticCode::InvalidSource;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    started_ = true;

    ExchangeStaticMeshBuilder builder{{failure, *allocator_, *input.registry, input.access,
                                       input.references, *input.registry->Names(), warnings_},
                                      *this,
                                      input};
    if (auto done = builder.Translate(); !done) {
        return done;
    }

    if (auto done = builder.ReadLods(); !done) {
        return done;
    }

    if (auto done = builder.ReadSlots(); !done) {
        return done;
    }

    if (auto done = builder.ReadSections(); !done) {
        return done;
    }

    if (auto done = builder.ReadSockets(); !done) {
        return done;
    }

    if (auto done = builder.ReadCollision(); !done) {
        return done;
    }

    if (auto done = builder.ReadAssetSettings(); !done) {
        return done;
    }

    if (builder.normalized != 0) {
        if (auto warned =
                builder.Warn(AssetDiagnosticCode::UnrealNameNormalized, builder.normalized, {});
            !warned) {
            return warned;
        }
    }

    builder.Finish();
    return Result<void>::Success();
}

} // namespace rocks
