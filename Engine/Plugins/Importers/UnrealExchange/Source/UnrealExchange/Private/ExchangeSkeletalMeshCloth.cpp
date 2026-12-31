#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.generated.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSharedConfig.generated.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSimMesh.h>
#include <UnrealExchange/ExchangeClothSettings.h>
#include <UnrealExchange/ExchangeSkeletalMeshSettings.h>

#include "ExchangeSettingValues.h"
#include "ExchangeSkeletalMeshCloth.h"

// 교환 스킨 메시의 천 → 천 값·LOD 바인딩이다(Docs/Design/UnrealExchange 20.2절). UE 덤프 모양은
// UClothingAssetCommon·FClothLODDataCommon·FClothPhysicalMeshData·FPointWeightMap·
// FClothVertBoneData UPROPERTY 그대로다(11.5절).

namespace rocks {

namespace exchange_skeletal_mesh_cloth {

using namespace exchange_detail;

// 천 설정 경고의 detail이다(스킨 메시 설정 테이블의 MeshClothingAssets 행).
constexpr uint64 ClothSettingsDetail =
    static_cast<uint64>(ExchangeSkeletalMeshSettingRow::MeshClothingAssets);
constexpr uint64 ClothUInt32Max = NumericLimits<uint32>::Max();
constexpr uint64 ClothUInt16Max = NumericLimits<uint16>::Max();
constexpr uint64 ClothUInt8Max = NumericLimits<uint8>::Max();
bool ReadClothUInt32(JsonValue value, uint32& out) noexcept {
    uint64 number = 0;
    const bool valid = ReadUInt(value, number) && number <= ClothUInt32Max;
    out = static_cast<uint32>(number);
    return valid;
}

// UE FVector3f `{X, Y, Z}`다.
bool ReadClothVec3(JsonValue value, Vec3& out) noexcept {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    const bool valid = value.IsObject() && Number(Member(value, "X"), x) &&
                       Number(Member(value, "Y"), y) && Number(Member(value, "Z"), z);
    out = Vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
    return valid;
}

// UE 칠한 map 대상 번호가 Rocks ClothWeightTarget에 있는지다(ClothSimulation 2.3절 — 값이 같다).
bool IsClothWeightTarget(uint64 value) noexcept {
    constexpr uint64 LastCommonTarget = static_cast<uint64>(ClothWeightTarget::OuterLift);
    return value <= LastCommonTarget ||
           value == static_cast<uint64>(ClothWeightTarget::TetherEndsMask);
}

// 하위 객체 경로의 마지막 구성 요소(`.`·`:`·`/` 뒤 — UE 객체 이름)다.
StringView ClothSubobjectName(StringView path) noexcept {
    // 구분자는 ASCII라 그 byte 자리에서 자른 결과도 유효한 UTF-8이다.
    usize start = 0;
    const char* text = path.Data();
    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (text[index] == '.' || text[index] == ':' || text[index] == '/') {
            start = index + 1;
        }
    }

    return path.SliceBytes(start, path.ByteCount() - start);
}

// 천 하나를 읽는 문맥이다(index = 천 번호 — 본문 실패·천 경고의 detail).
struct ClothReading {
    ExchangeMeshContext& context;
    // settings.MeshClothingAssets다(다른 천에서 펼친 설정을 찾는다).
    JsonValue assets;
    // lodMap을 맞출 메시 LOD 수다.
    usize meshLods = 0;

    Result<void> Intern(StringView text, Name& name, uint64 detail) noexcept {
        const StringView plain = WithoutNone(text);
        if (plain.IsEmpty()) {
            name = Name{};
            return Result<void>::Success();
        }

        auto interned = context.names.TryIntern(plain);
        if (!interned) {
            return context.Corrupt(detail);
        }

        name = interned.Value();
        return Result<void>::Success();
    }

    // UE FPointWeightMap `{Values, Name, CurrentTarget, bEnabled}`. Rocks에 없는 대상은
    // UnsupportedSetting(detail = MeshClothingAssets 행) 뒤 버린다(kept 거짓).
    Result<void> ReadWeightMap(JsonValue value, ClothWeightMap& map, bool& kept,
                               uint64 detail) noexcept {
        StringView name;
        uint64 target = 0;
        const JsonValue values = Member(value, "Values");
        if (!value.IsObject() || !ReadString(Member(value, "Name"), name) ||
            !ReadUInt(Member(value, "CurrentTarget"), target) ||
            !ReadBool(Member(value, "bEnabled"), map.enabled) || !values.IsArray()) {
            return context.Corrupt(detail);
        }

        kept = IsClothWeightTarget(target);
        if (!kept) {
            return context.Warn(AssetDiagnosticCode::UnsupportedSetting, ClothSettingsDetail,
                                "PointWeightMaps");
        }

        map.target = static_cast<ClothWeightTarget>(target);
        if (auto named = Intern(name, map.name, detail); !named) {
            return named;
        }

        if (auto reserved = map.values.TryReserve(values.Size()); !reserved) {
            return reserved;
        }

        for (usize at = 0; at < values.Size(); ++at) {
            double number = 0.0;
            if (!Number(values.At(at), number)) {
                return context.Corrupt(detail);
            }

            (void)map.values.TryPushBack(static_cast<float>(number));
        }

        return Result<void>::Success();
    }

    // UE FClothVertBoneData — 영향 수는 UE CalculateNumInfluences(ClothPhysicalMeshData.cpp:214–
    // 235)로 다시 센다: 처음 가중치 0인 칸 앞까지(UE의 INDEX_NONE 비교는 uint16과 견줘 늘 거짓이라
    // 가중치만 본다). 그 뒤 칸은 (0xFFFF, 0)이다(ClothSimulation 2.8절 정규화).
    Result<void> ReadBones(JsonValue value, ClothVertexBones& bones, uint64 detail) noexcept {
        const JsonValue indices = Member(value, "BoneIndices");
        const JsonValue weights = Member(value, "BoneWeights");
        if (!value.IsObject() || !indices.IsArray() || !weights.IsArray() ||
            indices.Size() != ClothMaxBoneInfluences || weights.Size() != ClothMaxBoneInfluences) {
            return context.Corrupt(detail);
        }

        bones.influenceCount = ClothMaxBoneInfluences;
        for (uint32 slot = 0; slot < ClothMaxBoneInfluences; ++slot) {
            uint64 bone = 0;
            double weight = 0.0;
            if (!ReadUInt(indices.At(slot), bone) || bone > ClothUInt16Max ||
                !Number(weights.At(slot), weight)) {
                return context.Corrupt(detail);
            }

            bones.boneIndices[slot] = static_cast<uint16>(bone);
            bones.boneWeights[slot] = static_cast<float>(weight);
            if (bones.influenceCount == ClothMaxBoneInfluences && bones.boneWeights[slot] == 0.0f) {
                bones.influenceCount = slot;
            }
        }

        for (uint32 slot = bones.influenceCount; slot < ClothMaxBoneInfluences; ++slot) {
            bones.boneIndices[slot] = ClothUnusedBoneSlot;
            bones.boneWeights[slot] = 0.0f;
        }

        return Result<void>::Success();
    }

    // UE FColor `{R, G, B, A}`(0–255)다.
    static bool ReadColor(JsonValue value, Color& out) noexcept {
        const JsonValue channels[] = {Member(value, "R"), Member(value, "G"), Member(value, "B"),
                                      Member(value, "A")};
        uint8* const targets[] = {&out.r, &out.g, &out.b, &out.a};
        for (usize index = 0; index < 4; ++index) {
            uint64 number = 0;
            if (!ReadUInt(channels[index], number) || number > ClothUInt8Max) {
                return false;
            }

            *targets[index] = static_cast<uint8>(number);
        }

        return true;
    }

    // UE FClothPhysicalMeshData. 쿠킹이 다시 만드는 칸(WeightMaps — 칠한 map에서,
    // InverseMasses·SelfCollision*·*Tethers)은 버린다(20.2절 2번).
    Result<void> ReadSimMesh(JsonValue value, ClothSimMesh& mesh, uint64 detail) noexcept {
        const JsonValue vertices = Member(value, "Vertices");
        const JsonValue normals = Member(value, "Normals");
        const JsonValue indices = Member(value, "Indices");
        const JsonValue bones = Member(value, "BoneData");
        const JsonValue colors = Member(value, "VertexColors");
        if (!value.IsObject() || !vertices.IsArray() || !normals.IsArray() || !indices.IsArray() ||
            !bones.IsArray() || !OptArray(colors) ||
            !ReadInt32(Member(value, "MaxBoneWeights"), mesh.maxBoneWeights) ||
            !OptInt32(Member(value, "NumFixedVerts"), mesh.fixedVertexCount)) {
            return context.Corrupt(detail);
        }

        const usize colorCount = colors.IsArray() ? colors.Size() : 0;
        if (vertices.Size() > ClothMaxSimVertices ||
            (colorCount != 0 && colorCount != vertices.Size())) {
            return context.Corrupt(detail);
        }

        if (!mesh.positions.TryReserve(vertices.Size()) ||
            !mesh.normals.TryReserve(normals.Size()) || !mesh.indices.TryReserve(indices.Size()) ||
            !mesh.boneData.TryReserve(bones.Size()) || !mesh.colors.TryReserve(colorCount)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize at = 0; at < vertices.Size(); ++at) {
            Vec3 position;
            if (!ReadClothVec3(vertices.At(at), position)) {
                return context.Corrupt(detail);
            }

            (void)mesh.positions.TryPushBack(position);
        }

        for (usize at = 0; at < normals.Size(); ++at) {
            Vec3 normal;
            if (!ReadClothVec3(normals.At(at), normal)) {
                return context.Corrupt(detail);
            }

            (void)mesh.normals.TryPushBack(normal);
        }

        for (usize at = 0; at < indices.Size(); ++at) {
            uint32 index = 0;
            if (!ReadClothUInt32(indices.At(at), index)) {
                return context.Corrupt(detail);
            }

            (void)mesh.indices.TryPushBack(index);
        }

        for (usize at = 0; at < colorCount; ++at) {
            Color color;
            if (!ReadColor(colors.At(at), color)) {
                return context.Corrupt(detail);
            }

            (void)mesh.colors.TryPushBack(color);
        }

        for (usize at = 0; at < bones.Size(); ++at) {
            ClothVertexBones bone;
            if (auto read = ReadBones(bones.At(at), bone, detail); !read) {
                return read;
            }

            (void)mesh.boneData.TryPushBack(bone);
        }

        return Result<void>::Success();
    }

    // UE FClothLODDataCommon `{PhysicalMeshData, bUseMultipleInfluences, SkinningKernelRadius,
    // bSmoothTransition, PointWeightMaps}`.
    Result<void> ReadLod(JsonValue value, ClothingLod& lod, uint64 detail) noexcept {
        const JsonValue maps = Member(value, "PointWeightMaps");
        if (!value.IsObject() ||
            !OptBool(Member(value, "bUseMultipleInfluences"), lod.useMultipleInfluences) ||
            !OptFloat(Member(value, "SkinningKernelRadius"), lod.skinningKernelRadius) ||
            !OptBool(Member(value, "bSmoothTransition"), lod.smoothTransition) || !OptArray(maps)) {
            return context.Corrupt(detail);
        }

        if (auto read = ReadSimMesh(Member(value, "PhysicalMeshData"), lod.simMesh, detail);
            !read) {
            return read;
        }

        for (usize at = 0; maps.IsArray() && at < maps.Size(); ++at) {
            ClothWeightMap map(lod.weightMaps.GetAllocator());
            bool kept = false;
            if (auto read = ReadWeightMap(maps.At(at), map, kept, detail); !read) {
                return read;
            }

            if (kept) {
                if (auto pushed = lod.weightMaps.TryPushBack(Move(map)); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

    // 설정 하위 객체의 펼친 값이다. UE는 공유 설정 객체 하나를 메시의 모든 천이 함께 가리키고
    // 덤프는 하위 객체를 처음 한 번만 펼친다(11.5절 — 다시 만나면 `{subobject}`뿐) — 그런 값은 같은
    // 경로로 펼친 천의 것을 쓴다. 없으면 invalid다.
    JsonValue ExpandedConfig(JsonValue config) const noexcept {
        StringView path;
        if (Member(config, "properties").IsObject() ||
            !ReadString(Member(config, "subobject"), path)) {
            return config;
        }

        for (usize index = 0; index < assets.Size(); ++index) {
            const JsonValue configs =
                Member(Member(assets.At(index), "properties"), "ClothConfigs");
            for (usize at = 0; configs.IsArray() && at < configs.Size(); ++at) {
                const JsonValue other = Member(configs.At(at), "value");
                StringView otherPath;
                if (Member(other, "properties").IsObject() &&
                    ReadString(Member(other, "subobject"), otherPath) && otherPath == path) {
                    return other;
                }
            }
        }

        return JsonValue{};
    }

    // ClothConfigs `[{key, value: {subobject, class, properties}}]` — Chaos 설정 둘만 옮기고 다른
    // 클래스는 UnsupportedSetting(key = 맵 키) 뒤 버린다. 번역 경고는 MeshClothingAssets 행으로
    // 옮긴다.
    Result<void> ReadConfigs(JsonValue configs, ClothingData& cloth, uint64 detail) noexcept {
        if (!OptArray(configs)) {
            return context.Corrupt(detail);
        }

        for (usize at = 0; configs.IsArray() && at < configs.Size(); ++at) {
            const JsonValue entry = configs.At(at);
            const JsonValue config = ExpandedConfig(Member(entry, "value"));
            StringView key;
            StringView type;
            if (!ReadString(Member(entry, "key"), key) || !config.IsObject() ||
                !ReadString(Member(config, "class"), type)) {
                return context.Corrupt(detail);
            }

            const bool shared = type == ExchangeChaosClothSharedConfigClass;
            if (type != ExchangeChaosClothConfigClass && !shared) {
                if (auto warned = context.Warn(AssetDiagnosticCode::UnsupportedSetting,
                                               ClothSettingsDetail, key);
                    !warned) {
                    return warned;
                }

                continue;
            }

            const usize firstWarning = context.warnings.Size();
            JsonDocument translated(context.allocator);
            if (auto done = context.Translate(Member(config, "properties"),
                                              shared ? ExchangeClothSharedConfigRows()
                                                     : ExchangeClothConfigRows(),
                                              ExchangeClass::SkeletalMesh, translated);
                !done) {
                return done;
            }

            for (usize warning = firstWarning; warning < context.warnings.Size(); ++warning) {
                context.warnings[warning].detail = ClothSettingsDetail;
            }

            auto read = shared ? context.ImportValue(translated.Root(), cloth.sharedConfig, detail)
                               : context.ImportValue(translated.Root(), cloth.config, detail);
            if (!read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    // LodMap을 메시 LOD 수로 맞춘다(모자라면 ClothNoLod, 넘치면 자르고 쓰던 칸이면
    // ClothLodMapTrimmed — 20.2절 3번).
    Result<void> ReadLodMap(JsonValue value, ClothingData& cloth, uint64 detail) noexcept {
        if (!OptArray(value)) {
            return context.Corrupt(detail);
        }

        bool trimmed = false;
        for (usize at = 0; value.IsArray() && at < value.Size(); ++at) {
            int32 entry = ClothNoLod;
            if (!ReadInt32(value.At(at), entry)) {
                return context.Corrupt(detail);
            }

            if (at >= meshLods) {
                trimmed = trimmed || entry != ClothNoLod;
                continue;
            }

            if (auto pushed = cloth.lodMap.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }

        while (cloth.lodMap.Size() < meshLods) {
            if (auto pushed = cloth.lodMap.TryPushBack(ClothNoLod); !pushed) {
                return pushed;
            }
        }

        return trimmed ? context.Warn(AssetDiagnosticCode::ClothLodMapTrimmed, detail, "LodMap")
                       : Result<void>::Success();
    }

    Result<void> ReadBoneLists(JsonValue properties, ClothingData& cloth, uint64 detail) noexcept {
        const JsonValue names = Member(properties, "UsedBoneNames");
        const JsonValue indices = Member(properties, "UsedBoneIndices");
        if (!OptArray(names) || !OptArray(indices) ||
            !OptInt32(Member(properties, "ReferenceBoneIndex"), cloth.referenceBoneIndex)) {
            return context.Corrupt(detail);
        }

        for (usize at = 0; names.IsArray() && at < names.Size(); ++at) {
            StringView text;
            Name name;
            if (!ReadString(names.At(at), text)) {
                return context.Corrupt(detail);
            }

            if (auto named = Intern(text, name, detail); !named) {
                return named;
            }

            if (auto pushed = cloth.usedBoneNames.TryPushBack(name); !pushed) {
                return pushed;
            }
        }

        for (usize at = 0; indices.IsArray() && at < indices.Size(); ++at) {
            int32 bone = 0;
            if (!ReadInt32(indices.At(at), bone)) {
                return context.Corrupt(detail);
            }

            if (auto pushed = cloth.usedBoneIndices.TryPushBack(bone); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 천 하나 `{subobject, class, properties}`(20.2절 2번).
    Result<void> ReadCloth(JsonValue item, usize index, ClothingData& cloth, AssetId& physics,
                           Guid& guid) noexcept {
        const uint64 detail = index;
        const JsonValue properties = Member(item, "properties");
        const JsonValue lods = Member(properties, "LodData");
        StringView path;
        if (!item.IsObject() || !ReadString(Member(item, "subobject"), path) ||
            !properties.IsObject() || !lods.IsArray() ||
            !exchange_settings::ReadUnrealGuid(Member(properties, "AssetGuid"), guid)) {
            return context.Corrupt(detail);
        }

        if (auto named = Intern(ClothSubobjectName(path), cloth.name, detail); !named) {
            return named;
        }

        bool present = false;
        if (auto read =
                context.DumpReference(Member(properties, "PhysicsAsset"), physics, present, detail);
            !read) {
            return read;
        }

        if (present && physics.IsNull()) {
            if (auto warned = context.Warn(AssetDiagnosticCode::ClothPhysicsAssetMissing, detail,
                                           "PhysicsAsset");
                !warned) {
                return warned;
            }
        }

        if (auto read = ReadConfigs(Member(properties, "ClothConfigs"), cloth, detail); !read) {
            return read;
        }

        if (auto reserved = cloth.lods.TryReserve(lods.Size()); !reserved) {
            return reserved;
        }

        for (usize at = 0; at < lods.Size(); ++at) {
            ClothingLod lod(cloth.lods.GetAllocator());
            if (auto read = ReadLod(lods.At(at), lod, detail); !read) {
                return read;
            }

            // 용량을 앞에서 잡았다.
            (void)cloth.lods.TryPushBack(Move(lod));
        }

        if (auto read = ReadLodMap(Member(properties, "LodMap"), cloth, detail); !read) {
            return read;
        }

        return ReadBoneLists(properties, cloth, detail);
    }
};

} // namespace exchange_skeletal_mesh_cloth

Result<void>
ExchangeSkeletalMeshClothReader::Read(exchange_detail::ExchangeMeshContext& context,
                                      ExchangeSkeletalMesh& mesh,
                                      const ExchangeSkeletalMeshInput& input) noexcept {
    using namespace exchange_skeletal_mesh_cloth;
    const JsonValue assets = Member(input.asset->settings, "MeshClothingAssets");
    if (!OptArray(assets)) {
        return context.Corrupt(ClothSettingsDetail);
    }

    const usize count = assets.IsArray() ? assets.Size() : 0;
    Array<Guid> guids(context.allocator);
    Array<AssetId> physics(context.allocator);
    if (!guids.TryReserve(count) || !physics.TryReserve(count) || !mesh.cloths_.TryReserve(count) ||
        !mesh.clothSpecs_.TryReserve(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ClothReading reading{context, assets, mesh.lodParts_.Size()};
    for (usize index = 0; index < count; ++index) {
        auto made = UniquePtr<ClothingData>::TryMake(context.allocator, context.allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        ClothingData& cloth = *made.Value();
        Guid guid;
        AssetId physicsAsset{};
        if (auto read = reading.ReadCloth(assets.At(index), index, cloth, physicsAsset, guid);
            !read) {
            return read;
        }

        // UE도 메시 안 천 이름·GUID가 겹치지 않는다(바인딩이 GUID로 찾는다).
        for (usize earlier = 0; earlier < index; ++earlier) {
            if (mesh.cloths_[earlier]->name == cloth.name || guids[earlier] == guid) {
                return context.Corrupt(index);
            }
        }

        (void)guids.TryPushBack(guid);
        (void)physics.TryPushBack(physicsAsset);
        (void)mesh.cloths_.TryPushBack(Move(made.Value()));
    }

    for (usize index = 0; index < count; ++index) {
        (void)mesh.clothSpecs_.TryPushBack(
            SkeletalMeshImportCloth{mesh.cloths_[index].Get(), physics[index]});
    }

    // 바인딩(data.lods[i].clothBindings — 없는 키는 바인딩 없음, 20.2절 4번). detail = LOD.
    const JsonValue lods = Member(input.asset->data, "lods");
    for (usize lod = 0; lod < mesh.lodParts_.Size(); ++lod) {
        const JsonValue bindings = Member(lods.At(lod), "clothBindings");
        ExchangeSkeletalMesh::LodParts& parts = mesh.lodParts_[lod];
        parts.bindingStart = mesh.clothBindings_.Size();
        if (!OptArray(bindings)) {
            return context.Corrupt(lod);
        }

        for (usize at = 0; bindings.IsArray() && at < bindings.Size(); ++at) {
            const JsonValue item = bindings.At(at);
            SkeletalMeshClothBinding binding;
            Guid guid;
            if (!ReadClothUInt32(Member(item, "section"), binding.section) ||
                !exchange_settings::ReadUnrealGuid(Member(item, "assetGuid"), guid) ||
                !ReadClothUInt32(Member(item, "assetLod"), binding.clothLod)) {
                return context.Corrupt(lod);
            }

            binding.dataIndex = static_cast<uint32>(count);
            for (usize cloth = 0; cloth < count; ++cloth) {
                if (guids[cloth] == guid) {
                    binding.dataIndex = static_cast<uint32>(cloth);
                }
            }

            // 없는 GUID, clothLod가 그 천 lodMap[메시 LOD]와 다름(ClothSimulation 7.7절).
            const bool found = binding.dataIndex < count;
            const int32 mapped = found ? mesh.cloths_[binding.dataIndex]->lodMap[lod] : ClothNoLod;
            if (!found || mapped < 0 || static_cast<uint32>(mapped) != binding.clothLod) {
                return context.Corrupt(lod);
            }

            if (auto pushed = mesh.clothBindings_.TryPushBack(binding); !pushed) {
                return pushed;
            }
        }

        parts.bindingCount = mesh.clothBindings_.Size() - parts.bindingStart;
    }

    return Result<void>::Success();
}

} // namespace rocks
