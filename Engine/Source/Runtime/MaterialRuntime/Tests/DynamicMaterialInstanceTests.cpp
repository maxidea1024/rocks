#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <MaterialRuntime/DynamicMaterialInstance.h>
#include <MaterialSchema/MaterialArtifactValidation.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 동적 머티리얼 인스턴스 시험이다(Docs/Design/UiToolkit 41.12절 b4 3항, MaterialSystem 9.6절).
using namespace rocks;
using namespace rocks::material;

namespace dynamic_material_instance_tests_file {

// 시험 표의 slot이다(parameterId 순 — 정렬된 표).
enum Slot : uint32 {
    GlowSlot,
    TintSlot,
    OffsetSlot,
    MaskSlot,
    DetailSlot,
    SwitchSlot,
    ToggleSlot,
    LabelSlot,
    CallGlowSlot,
    FirstDupSlot,
    SecondDupSlot,
    SmokeSlot,
    GroundSlot,
    SlotCount
};

// 시험 표의 번호 공간 크기다(Smoke는 SVT 1번, Ground는 가상 텍스처 2번).
constexpr uint32 Textures = 1;
constexpr uint32 Volumes = 2;
constexpr uint32 Grounds = 3;

constexpr DynamicMaterialReferenceCounts CountsOf(uint32 textures, uint32 volumes,
                                                  uint32 grounds) noexcept {
    DynamicMaterialReferenceCounts counts;
    counts.textures = textures;
    counts.sparseVolumeTextures = volumes;
    counts.virtualTextures = grounds;
    return counts;
}

constexpr DynamicMaterialReferenceCounts Counts = CountsOf(Textures, Volumes, Grounds);

struct Fixture {
    Fixture() noexcept : names(allocator), table(allocator) {
        ready = names.Initialize().IsOk();
        ready = ready && Add(MaterialParameterType::Scalar, "Glow") &&
                Add(MaterialParameterType::Vector, "Tint") &&
                Add(MaterialParameterType::DoubleVector, "Offset") &&
                Add(MaterialParameterType::Texture, "Mask", 0) &&
                Add(MaterialParameterType::Texture, "Detail", 0) &&
                Add(MaterialParameterType::StaticSwitch, "Switch") &&
                Add(MaterialParameterType::DynamicBool, "Toggle") &&
                Add(MaterialParameterType::Texture, "Label") &&
                Add(MaterialParameterType::Scalar, "Glow", NoMaterialReference, true) &&
                Add(MaterialParameterType::Scalar, "Dup") &&
                Add(MaterialParameterType::Scalar, "Dup") &&
                Add(MaterialParameterType::SparseVolumeTexture, "Smoke", 1) &&
                Add(MaterialParameterType::RuntimeVirtualTexture, "Ground", 2);
        if (ready) {
            table[GlowSlot].defaults[0] = 0.25;
            // 글꼴 파라미터는 페이지 텍스처를 가리키는 Texture 항목이다(MaterialSystem 6.15절 5항).
            table[LabelSlot].isFont = true;
        }
    }

    bool Add(MaterialParameterType type, StringView name, uint32 texture = NoMaterialReference,
             bool functionScope = false) noexcept {
        if (!table.TryEmplaceBack(allocator)) {
            return false;
        }

        MaterialParameterInfo& parameter = table.Last();
        parameter.key.parameterId = Guid{0x100 + table.Size(), 1};
        parameter.type = type;
        parameter.texture = texture;
        auto interned = names.TryIntern(name);
        if (!interned) {
            return false;
        }

        parameter.name = interned.Value();
        if (functionScope) {
            parameter.key.scope.kind = ParameterScopeKind::FunctionCall;
            return parameter.key.scope.callPath.TryPushBack(Guid{0x900, 9}).IsOk();
        }

        return true;
    }

    Name Find(StringView text) noexcept {
        auto interned = names.TryIntern(text);
        return interned ? interned.Value() : Name{};
    }

    SystemAllocator allocator;
    NamePool names;
    Array<MaterialParameterInfo> table;
    bool ready = false;
};

float QuietNaN(uint32 payload) noexcept {
    return platform::BitCast<float>(0x7fc00000u | payload);
}

// 만들기·찾기: 부모 표를 깊게 복사하고, 키는 이진 탐색, 이름은 전역 scope에서만 찾는다(없음
// NotFound, 모호 InvalidArgument, 함수 호출 scope는 이름으로 잡히지 않는다).
TEST(MaterialRuntime_DynamicInstanceFind) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(ValidateMaterialParameterTable(fixture.table.View()));
    auto created =
        DynamicMaterialInstance::TryCreate(fixture.table.View(), Counts, fixture.allocator);
    REQUIRE(created);
    DynamicMaterialInstance& instance = created.Value();
    CHECK(instance.ParameterCount() == SlotCount);
    CHECK(instance.BaseTextureCount() == 1 && instance.TextureCount() == 1);
    CHECK(instance.Version() == 0);

    for (uint32 slot = 0; slot < SlotCount; ++slot) {
        auto found = instance.FindSlot(fixture.table[slot].key);
        REQUIRE(found);
        CHECK(found.Value() == slot);
    }

    ParameterKey missing(fixture.allocator);
    missing.parameterId = Guid{0x50, 1};
    auto notFound = instance.FindSlot(missing);
    REQUIRE(!notFound);
    CHECK(notFound.Error() == ErrorCode::NotFound);

    // "Glow"는 전역 하나와 함수 호출 scope 하나다 — 이름은 전역만 본다.
    auto glow = instance.FindSlot(fixture.Find("Glow"));
    REQUIRE(glow);
    CHECK(glow.Value() == GlowSlot);
    auto dup = instance.FindSlot(fixture.Find("Dup"));
    REQUIRE(!dup);
    CHECK(dup.Error() == ErrorCode::InvalidArgument);
    auto unknown = instance.FindSlot(fixture.Find("Unknown"));
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);

    // 다른 pool의 같은 글자는 문맥 오류다(없다고 하지 않는다).
    NamePool other(fixture.allocator);
    REQUIRE(other.Initialize());
    auto foreign = other.TryIntern("Glow");
    REQUIRE(foreign);
    auto wrongPool = instance.FindSlot(foreign.Value());
    REQUIRE(!wrongPool);
    CHECK(wrongPool.Error() == ErrorCode::WrongContext);

    // 사본은 원본과 독립이다.
    fixture.table[GlowSlot].defaults[0] = 9.0;
    CHECK(instance.Parameters()[GlowSlot].defaults[0] == 0.25);
    CHECK(instance.Parameters()[CallGlowSlot].key.scope.callPath.Size() == 1);
}

// 설정: 종류별 값, 오류(범위·static·미적용·종류 다름), version은 값이 비트로 바뀔 때만 오른다.
TEST(MaterialRuntime_DynamicInstanceSetValues) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto created =
        DynamicMaterialInstance::TryCreate(fixture.table.View(), Counts, fixture.allocator);
    REQUIRE(created);
    DynamicMaterialInstance& instance = created.Value();

    REQUIRE(instance.SetScalar(GlowSlot, 0.5f));
    CHECK(instance.Parameters()[GlowSlot].defaults[0] == 0.5);
    CHECK(instance.Version() == 1);
    REQUIRE(instance.SetScalar(GlowSlot, 0.5f));
    CHECK(instance.Version() == 1);

    // NaN도 같은 비트면 같고, 다른 payload면 다르다.
    REQUIRE(instance.SetScalar(GlowSlot, QuietNaN(1)));
    CHECK(instance.Version() == 2);
    REQUIRE(instance.SetScalar(GlowSlot, QuietNaN(1)));
    CHECK(instance.Version() == 2);
    REQUIRE(instance.SetScalar(GlowSlot, QuietNaN(2)));
    CHECK(instance.Version() == 3);

    REQUIRE(instance.SetVector(TintSlot, LinearColor(0.1f, 0.2f, 0.3f, 0.4f)));
    CHECK(instance.Parameters()[TintSlot].defaults[2] == static_cast<double>(0.3f));
    const double offset[] = {1.0, 2.0, 3.0, 4.0};
    REQUIRE(instance.SetDoubleVector(OffsetSlot, offset));
    CHECK(instance.Parameters()[OffsetSlot].defaults[3] == 4.0);
    REQUIRE(instance.SetBool(ToggleSlot, true));
    CHECK(instance.Parameters()[ToggleSlot].defaults[0] == 1.0);
    REQUIRE(instance.SetBool(ToggleSlot, false));
    CHECK(instance.Parameters()[ToggleSlot].defaults[0] == 0.0);
    CHECK(instance.Version() == 7);

    auto mismatch = instance.SetScalar(TintSlot, 1.0f);
    REQUIRE(!mismatch);
    CHECK(mismatch.Error() == ErrorCode::TypeMismatch);
    auto staticValue = instance.SetBool(SwitchSlot, true);
    REQUIRE(!staticValue);
    CHECK(staticValue.Error() == ErrorCode::Unsupported);
    auto range = instance.SetScalar(SlotCount, 1.0f);
    REQUIRE(!range);
    CHECK(range.Error() == ErrorCode::InvalidArgument);
    CHECK(instance.Version() == 7);

    auto type = instance.SlotType(ToggleSlot);
    REQUIRE(type);
    CHECK(type.Value() == MaterialParameterType::DynamicBool);
    auto badType = instance.SlotType(SlotCount);
    REQUIRE(!badType);
    CHECK(badType.Error() == ErrorCode::InvalidArgument);

    // 글꼴 파라미터의 페이지도 텍스처로 바꾼다. 표시는 사본에 남는다.
    REQUIRE(instance.SetTexture(LabelSlot, 0));
    CHECK(instance.Parameters()[LabelSlot].texture == 0);
    CHECK(instance.Parameters()[LabelSlot].isFont && !instance.Parameters()[MaskSlot].isFont);
    CHECK(instance.Version() == 8);
}

// 텍스처: 번호는 NoMaterialReference이거나 칸 수 미만, SetTextureCount는 처음 칸 수 이상이고 쓰는
// 번호를 모두 덮어야 하며 version을 올리지 않는다. 부모 값은 되돌리기용으로 남는다.
TEST(MaterialRuntime_DynamicInstanceTextures) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto created =
        DynamicMaterialInstance::TryCreate(fixture.table.View(), Counts, fixture.allocator);
    REQUIRE(created);
    DynamicMaterialInstance& instance = created.Value();

    REQUIRE(instance.SetTexture(MaskSlot, NoMaterialReference));
    CHECK(instance.Version() == 1);
    auto outside = instance.SetTexture(MaskSlot, 1);
    REQUIRE(!outside);
    CHECK(outside.Error() == ErrorCode::InvalidArgument);

    REQUIRE(instance.SetTextureCount(3));
    CHECK(instance.Version() == 1);
    REQUIRE(instance.SetTexture(MaskSlot, 2));
    REQUIRE(instance.SetTexture(DetailSlot, 1));
    CHECK(instance.Parameters()[MaskSlot].texture == 2);
    CHECK(instance.Parameters()[DetailSlot].texture == 1);
    CHECK(instance.Version() == 3);

    auto shrink = instance.SetTextureCount(2);
    REQUIRE(!shrink);
    CHECK(shrink.Error() == ErrorCode::InvalidArgument);
    auto belowBase = instance.SetTextureCount(0);
    REQUIRE(!belowBase);
    CHECK(belowBase.Error() == ErrorCode::InvalidArgument);
    CHECK(instance.TextureCount() == 3);

    auto parent = instance.ParentTexture(MaskSlot);
    REQUIRE(parent);
    CHECK(parent.Value() == 0);
    auto notTexture = instance.ParentTexture(GlowSlot);
    REQUIRE(!notTexture);
    CHECK(notTexture.Error() == ErrorCode::TypeMismatch);
}

// sparse volume texture: 번호는 SVT 표 안이거나 없음이고 텍스처 칸 수와 무관하다(번호 공간이 따로 —
// MaterialSystem 6.14절 9항). 두 설정 함수는 서로의 종류를 받지 않는다.
TEST(MaterialRuntime_DynamicInstanceSparseVolumeTextures) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto created =
        DynamicMaterialInstance::TryCreate(fixture.table.View(), Counts, fixture.allocator);
    REQUIRE(created);
    DynamicMaterialInstance& instance = created.Value();
    CHECK(instance.SparseVolumeTextureCount() == Volumes);
    CHECK(instance.Parameters()[SmokeSlot].texture == 1);

    REQUIRE(instance.SetSparseVolumeTexture(SmokeSlot, 0));
    CHECK(instance.Parameters()[SmokeSlot].texture == 0);
    CHECK(instance.Version() == 1);
    REQUIRE(instance.SetSparseVolumeTexture(SmokeSlot, 0));
    CHECK(instance.Version() == 1);
    REQUIRE(instance.SetSparseVolumeTexture(SmokeSlot, NoMaterialReference));
    CHECK(instance.Version() == 2);

    // 텍스처 런타임 칸을 늘려도 SVT 번호 공간은 그대로다.
    REQUIRE(instance.SetTextureCount(Volumes + 2));
    auto outside = instance.SetSparseVolumeTexture(SmokeSlot, Volumes);
    REQUIRE(!outside);
    CHECK(outside.Error() == ErrorCode::InvalidArgument);
    CHECK(instance.Parameters()[SmokeSlot].texture == NoMaterialReference);

    auto textureSlot = instance.SetSparseVolumeTexture(MaskSlot, 0);
    REQUIRE(!textureSlot);
    CHECK(textureSlot.Error() == ErrorCode::TypeMismatch);
    auto volumeSlot = instance.SetTexture(SmokeSlot, 0);
    REQUIRE(!volumeSlot);
    CHECK(volumeSlot.Error() == ErrorCode::TypeMismatch);
    auto range = instance.SetSparseVolumeTexture(SlotCount, 0);
    REQUIRE(!range);
    CHECK(range.Error() == ErrorCode::InvalidArgument);
    CHECK(instance.Version() == 2);

    auto parent = instance.ParentTexture(SmokeSlot);
    REQUIRE(parent);
    CHECK(parent.Value() == 1);

    // SVT 번호가 SVT 표 밖이면 텍스처 칸 수가 충분해도 손상이다.
    auto corrupt = DynamicMaterialInstance::TryCreate(
        fixture.table.View(), CountsOf(Volumes, Volumes - 1, Grounds), fixture.allocator);
    REQUIRE(!corrupt);
    CHECK(corrupt.Error() == ErrorCode::CorruptData);

    DynamicMaterialInstance moved(Move(instance));
    CHECK(moved.SparseVolumeTextureCount() == Volumes);
    CHECK(instance.SparseVolumeTextureCount() == 0);
}

// 런타임 가상 텍스처: 번호 공간이 따로이고, 소유자가 붙인 칸은 수를 알린 뒤에만 쓸 수 있다. 처음
// 수보다 줄이거나 쓰는 칸을 없앨 수 없다(VirtualTexture 7.7절).
TEST(MaterialRuntime_DynamicInstanceVirtualTextures) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto created =
        DynamicMaterialInstance::TryCreate(fixture.table.View(), Counts, fixture.allocator);
    REQUIRE(created);
    DynamicMaterialInstance& instance = created.Value();
    CHECK(instance.VirtualTextureCount() == Grounds);
    CHECK(instance.Parameters()[GroundSlot].texture == 2);

    REQUIRE(instance.SetVirtualTexture(GroundSlot, 0));
    REQUIRE(instance.SetVirtualTexture(GroundSlot, 0));
    CHECK(instance.Version() == 1);
    REQUIRE(instance.SetTextureCount(Grounds + 5));
    CHECK(instance.SetVirtualTexture(GroundSlot, Grounds).Error() == ErrorCode::InvalidArgument);
    REQUIRE(instance.SetVirtualTextureCount(Grounds + 1));
    REQUIRE(instance.SetVirtualTexture(GroundSlot, Grounds));
    CHECK(instance.Parameters()[GroundSlot].texture == Grounds && instance.Version() == 2);
    CHECK(instance.SetVirtualTextureCount(Grounds).Error() == ErrorCode::InvalidArgument);
    REQUIRE(instance.SetVirtualTexture(GroundSlot, NoMaterialReference));
    REQUIRE(instance.SetVirtualTextureCount(Grounds));
    CHECK(instance.SetVirtualTextureCount(Grounds - 1).Error() == ErrorCode::InvalidArgument);
    CHECK(instance.VirtualTextureCount() == Grounds && instance.Version() == 3);

    CHECK(instance.SetVirtualTexture(MaskSlot, 0).Error() == ErrorCode::TypeMismatch);
    CHECK(instance.SetTexture(GroundSlot, 0).Error() == ErrorCode::TypeMismatch);
    CHECK(instance.SetSparseVolumeTexture(GroundSlot, 0).Error() == ErrorCode::TypeMismatch);
    CHECK(instance.SetVirtualTexture(SlotCount, 0).Error() == ErrorCode::InvalidArgument);
    auto parent = instance.ParentTexture(GroundSlot);
    REQUIRE(parent);
    CHECK(parent.Value() == 2);

    auto corrupt = DynamicMaterialInstance::TryCreate(
        fixture.table.View(), CountsOf(Grounds, Grounds, Grounds - 1), fixture.allocator);
    REQUIRE(!corrupt);
    CHECK(corrupt.Error() == ErrorCode::CorruptData);

    DynamicMaterialInstance moved(Move(instance));
    CHECK(moved.VirtualTextureCount() == Grounds && instance.VirtualTextureCount() == 0);
}

// 부모 표 검사(정렬·유일, 텍스처 값 범위)와 이동(원본은 빈 표).
TEST(MaterialRuntime_DynamicInstanceCreateAndMove) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto outside = DynamicMaterialInstance::TryCreate(
        fixture.table.View(), CountsOf(0, Volumes, Grounds), fixture.allocator);
    REQUIRE(!outside);
    CHECK(outside.Error() == ErrorCode::CorruptData);

    Fixture unsorted;
    REQUIRE(unsorted.ready);
    unsorted.table[TintSlot].key.parameterId = Guid{0x1, 1};
    auto corrupt =
        DynamicMaterialInstance::TryCreate(unsorted.table.View(), Counts, fixture.allocator);
    REQUIRE(!corrupt);
    CHECK(corrupt.Error() == ErrorCode::CorruptData);

    auto created =
        DynamicMaterialInstance::TryCreate(fixture.table.View(), Counts, fixture.allocator);
    REQUIRE(created);
    REQUIRE(created.Value().SetScalar(GlowSlot, 2.0f));
    DynamicMaterialInstance moved(Move(created.Value()));
    CHECK(moved.ParameterCount() == SlotCount && moved.Version() == 1);
    CHECK(created.Value().ParameterCount() == 0 && created.Value().Version() == 0);
    CHECK(created.Value().TextureCount() == 0);
}

} // namespace dynamic_material_instance_tests_file
