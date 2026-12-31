#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageReader.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/WaveTableBank.h>
#include <AudioAssets/WaveTableBankAssetHooks.h>
#include <AudioTools/WaveTableBankCook.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// AU10f10b WaveTable bank 시험이다(Docs/Design/AudioSystem 3.57.47절): 설정 → 표(해상도·
// FixedSampleRate·비트 깊이·곡선·Custom 키 없음 직선), Shared·Custom 곡선 에셋, File entry(원본
// bulk·Maximum 해상도·reader 없음·손상), 설정 오류, tables bulk 왕복·손상, LoadTables 재사용,
// 쿠킹(tables 싣기·로드 뒤 같은 표·설정 오류 진단), Build 의존 hook(곡선 에셋).
using namespace rocks;
namespace wave_table_bank_tests_file {

namespace {

constexpr uint64 BankAssetHigh = 0x5754424b54455354ull;

AssetId BankAssetId(uint64 seed) noexcept {
    return AssetId{Guid{BankAssetHigh, seed}};
}

bool Near(double left, double right, double tolerance = 1e-4) noexcept {
    return platform::PlatformMath::Abs(left - right) < tolerance;
}

Result<Span<const uint8>> ReadMemoryBulk(void* context, const BulkDataRef& ref) noexcept {
    return static_cast<MemoryBulkSource*>(context)->ReadBulk(ref);
}

Result<Span<const uint8>> ReadPackageBulk(void* context, const BulkDataRef& ref) noexcept {
    return static_cast<const Package*>(context)->BulkBytes(ref);
}

// quiet NaN 비트(0x7FC00000)다.
constexpr uint32 QuietNanBits = 0x7FC00000u;

float QuietNan() noexcept {
    float value = 0.0f;
    platform::MemoryCopy(&value, &QuietNanBits, sizeof(value));
    return value;
}

Array<uint8> FloatBytes(Allocator& allocator, Span<const float> values) noexcept {
    Array<uint8> bytes(allocator);
    if (bytes.TryResize(values.Size() * sizeof(float))) {
        platform::MemoryCopy(bytes.Data(), values.Data(), values.Size() * sizeof(float));
    }

    return bytes;
}

struct BankScene {
    BankScene() noexcept
        : types(allocator), registration(types, allocator), sourceBulk(allocator),
          profile(allocator), entry(allocator) {
        ready = RegisterAudioAssetsTypes(registration).IsOk();
        RegistryOptions options;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x5754424bull, 1}, options);
        auto other = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                        ContextId{0x5754424bull, 2}, options);
        if (made && other) {
            editor = Move(made.Value());
            cooked = Move(other.Value());
        }

        ready = ready && editor.Get() != nullptr && cooked.Get() != nullptr &&
                static_cast<bool>(profile.id.TryAssign("Windows")) && MakeBank(1);
    }

    ~BankScene() noexcept {
        package.Reset();
        curvePackage.Reset();
        editor.Reset();
        cooked.Reset();
        CHECK(registration.Unregister());
    }

    ObjectAccessContext Access() const noexcept {
        return editor->OwnerAccess();
    }

    bool MakeBank(uint64 id) noexcept {
        package.Reset();
        asset = BankAssetId(id);
        auto made = NewPackage(*editor, Access(), asset, PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        auto created = editor->NewObject<WaveTableBank>(Access(), TypeIdOf<WaveTableBank>(),
                                                        package.Handle(), "");
        if (!created) {
            return false;
        }

        bank = created.Value().Handle();
        return true;
    }

    // 다른 패키지에 키 하나(value)인 곡선 에셋을 만든다(addKey가 거짓이면 키 없는 곡선).
    bool MakeCurve(uint64 id, float value, bool addKey = true) noexcept {
        curvePackage.Reset();
        curveAsset = BankAssetId(id);
        auto made = NewPackage(*editor, Access(), curveAsset, PackageKind::Editor);
        if (!made) {
            return false;
        }

        curvePackage = Move(made.Value());
        auto created = editor->NewObject<FloatCurveAsset>(Access(), TypeIdOf<FloatCurveAsset>(),
                                                          curvePackage.Handle(), "");
        if (!created) {
            return false;
        }

        curve = created.Value().Handle();
        auto borrowed = editor->ResolveForWrite<FloatCurveAsset>(Access(), curve);
        return borrowed && borrowed.Value().Get() &&
               (!addKey || borrowed.Value().Get().Value()->curve.TryAddKey(0.0f, value).IsOk());
    }

    // bank를 쓰기로 빌려 fill(bank)을 부른다.
    template <class Fill>
    bool Edit(Fill&& fill) noexcept {
        auto borrowed = editor->ResolveForWrite<WaveTableBank>(Access(), bank);
        if (!borrowed || !borrowed.Value().Get()) {
            return false;
        }

        return fill(*borrowed.Value().Get().Value());
    }

    // entry 하나를 더하고 그 색인을 돌려준다(실패하면 MaxWaveTableBankEntries + 1).
    usize AddEntry(WaveTableBank& target, WaveTableEntryCurve curveKind,
                   WaveTableEntryBitDepth depth = WaveTableEntryBitDepth::Float) noexcept {
        auto index = editor->AddElement(Access(), bank, target.entries);
        if (!index) {
            return MaxWaveTableBankEntries + 1;
        }

        target.entries[index.Value()].curve = curveKind;
        target.entries[index.Value()].bitDepth = depth;
        return index.Value();
    }

    Result<void> Rebuild() noexcept {
        auto borrowed = editor->ResolveForWrite<WaveTableBank>(Access(), bank);
        if (!borrowed || !borrowed.Value().Get()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return borrowed.Value().Get().Value()->RebuildTables(allocator, *editor, Access(),
                                                             &ReadMemoryBulk, &sourceBulk);
    }

    WaveTableBankRef Data() noexcept {
        auto borrowed = editor->Resolve<WaveTableBank>(Access(), bank);
        return borrowed && borrowed.Value().Get() ? borrowed.Value().Get().Value()->Data()
                                                  : WaveTableBankRef{};
    }

    Result<void> Cook(MemoryPackageSink& sink, AssetDiagnostic& failure) noexcept {
        entry.id = asset;
        CookContext context;
        context.allocator = &allocator;
        context.registry = editor.Get();
        context.access = Access();
        context.package = package.Handle();
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &sourceBulk;
        context.sink = &sink;
        context.failure = &failure;
        return processor.Cook(context);
    }

    // 쿠킹 패키지를 쿠킹 Registry로 올려 bank 표를 올린다.
    WaveTableBankRef LoadCooked(Span<const uint8> bytes) noexcept {
        Array<uint8> copy(allocator);
        if (!copy.TryAppend(bytes)) {
            return {};
        }

        PackageLoadOptions options;
        options.read.expectedKind = PackageKind::Cooked;
        auto made = UniquePtr<PackageLoadState>::TryMake(allocator, allocator, *cooked, types,
                                                         cooked->OwnerAccess(), options);
        if (!made || !made.Value()->Prepare(Move(copy), nullptr)) {
            return {};
        }

        ConstructionContext transaction(*cooked, cooked->OwnerAccess());
        PackageLoadState* pointers[1] = {made.Value().Get()};
        ObjectHandle handles[1] = {};
        RootRef<Object> roots[1];
        if (!InstantiatePackages(transaction, Span<PackageLoadState* const>(pointers, 1), nullptr,
                                 Span<ObjectHandle>(handles), nullptr) ||
            !transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots))) {
            return {};
        }

        auto child = cooked->FindChild(cooked->OwnerAccess(), handles[0], "");
        auto owner = cooked->Resolve<Package>(cooked->OwnerAccess(), handles[0]);
        if (!child || !owner || !owner.Value().Get()) {
            return {};
        }

        auto borrowed =
            cooked->ResolveForWrite<WaveTableBank>(cooked->OwnerAccess(), child.Value());
        if (!borrowed || !borrowed.Value().Get()) {
            return {};
        }

        WaveTableBank& loaded = *borrowed.Value().Get().Value();
        const Package* source = owner.Value().Get().Value();
        if (!loaded.LoadTables(allocator, &ReadPackageBulk, const_cast<Package*>(source))) {
            return {};
        }

        return loaded.Data();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    UniquePtr<ObjectRegistry> editor;
    UniquePtr<ObjectRegistry> cooked;
    RootRef<Package> package;
    RootRef<Package> curvePackage;
    ObjectHandle bank{};
    ObjectHandle curve{};
    AssetId asset{};
    AssetId curveAsset{};
    MemoryBulkSource sourceBulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    WaveTableBankCookProcessor processor;
    bool ready = false;
};

} // namespace

// 곡선 entry: 해상도 표본 수, 비트 깊이, 양극 값, Custom 키 없음은 직선 y = x, FixedSampleRate.
TEST(WaveTableBank_BuildCurves) {
    BankScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](WaveTableBank& bank) {
        bank.resolution = WaveTableBankResolution::R8;
        return scene.AddEntry(bank, WaveTableEntryCurve::Linear, WaveTableEntryBitDepth::Pcm16) ==
                   0 &&
               scene.AddEntry(bank, WaveTableEntryCurve::Sin) == 1 &&
               scene.AddEntry(bank, WaveTableEntryCurve::Custom) == 2;
    }));
    CHECK(scene.Edit([](WaveTableBank& bank) { return !bank.MakeRef(); }));
    REQUIRE(scene.Rebuild());
    const WaveTableBankRef data = scene.Data();
    REQUIRE(data && data->Count() == 3);
    CHECK(data->bipolar && data->sampleRate == 0);
    const audio::WaveTableView linear = data->Table(0);
    CHECK(linear.count == 8 && linear.bitDepth == audio::WaveTableBitDepth::Pcm16);
    CHECK(Near(linear.Sample(2), -16383.0 / 32767.0, 1e-6) && linear.finalValue == 1.0f);
    const audio::WaveTableView sine = data->Table(1);
    CHECK(sine.bitDepth == audio::WaveTableBitDepth::Float && Near(sine.finalValue, 0.5));
    const audio::WaveTableView identity = data->Table(2);
    CHECK(identity.Sample(3) == 0.375f && identity.finalValue == 1.0f);
    CHECK(scene.Edit([&](WaveTableBank& bank) {
        auto ref = bank.MakeRef();
        return ref && ref.Value().Get() == data.Get();
    }));

    // FixedSampleRate: ⌊100 · 0.05⌋ = 5 표본, 재생 표본률 100.
    REQUIRE(scene.Edit([](WaveTableBank& bank) {
        bank.sampleMode = WaveTableBankSampleMode::FixedSampleRate;
        bank.sampleRate = 100;
        bank.entries[0].duration = 0.05f;
        return true;
    }));
    REQUIRE(scene.Rebuild());
    CHECK(scene.Data()->Table(0).count == 5 && scene.Data()->sampleRate == 100);
}

// Shared·Custom 곡선 에셋: 키 하나(0.25)인 곡선이면 표 전체와 finalValue가 0.25다. Shared 참조가
// 없으면 InvalidArgument이고 앞 데이터를 둔다.
TEST(WaveTableBank_CurveAssets) {
    BankScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.MakeCurve(50, 0.25f));
    REQUIRE(scene.Edit([&](WaveTableBank& bank) {
        bank.resolution = WaveTableBankResolution::R16;
        return scene.AddEntry(bank, WaveTableEntryCurve::Shared) == 0 &&
               scene.editor
                   ->SetElementReference(scene.Access(), scene.bank, bank.entries, 0,
                                         bank.entries[0].shared, scene.curve)
                   .IsOk() &&
               scene.AddEntry(bank, WaveTableEntryCurve::Custom) == 1 &&
               scene.editor
                   ->SetElementReference(scene.Access(), scene.bank, bank.entries, 1,
                                         bank.entries[1].custom.asset, scene.curve)
                   .IsOk();
    }));
    REQUIRE(scene.Rebuild());
    const WaveTableBankRef data = scene.Data();
    REQUIRE(data && data->Count() == 2);
    for (uint32 table = 0; table < 2; ++table) {
        CHECK(data->Table(table).count == 16 && data->Table(table).Sample(7) == 0.25f &&
              data->Table(table).finalValue == 0.25f);
    }

    // Build 의존 hook은 곡선 에셋을 한 번 보고한다(두 entry가 같은 에셋).
    AssetTypeHookTable hooks(scene.allocator, scene.types);
    Array<AssetTypeHookRegistration> tokens(scene.allocator);
    REQUIRE(RegisterWaveTableBankAssetHooks(hooks, tokens));
    AssetDependencySink sink(scene.allocator);
    REQUIRE(hooks.CollectBuildDependencies(*scene.editor, scene.Access(), scene.bank,
                                           TypeIdOf<WaveTableBank>(), scene.asset, sink));
    REQUIRE(sink.Dependencies().Size() == 1);
    CHECK(sink.Dependencies()[0].asset == scene.curveAsset);

    REQUIRE(scene.Edit([&](WaveTableBank& bank) {
        return scene.editor
            ->SetElementReference(scene.Access(), scene.bank, bank.entries, 0,
                                  bank.entries[0].shared, ObjectHandle{})
            .IsOk();
    }));
    CHECK(scene.Rebuild().Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Data().Get() == data.Get());
}

// 키 없는 곡선 에셋을 참조한 Custom은 y = x가 아니라 Shared와 같이 평가한다(빈 곡선 0). 키 없는
// 인라인 Custom만 y = x다(UE 기본 키는 인라인 곡선에만).
TEST(WaveTableBank_EmptyCurveAsset) {
    BankScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.MakeCurve(51, 0.0f, false));
    REQUIRE(scene.Edit([&](WaveTableBank& bank) {
        bank.resolution = WaveTableBankResolution::R8;
        return scene.AddEntry(bank, WaveTableEntryCurve::Custom) == 0 &&
               scene.editor
                   ->SetElementReference(scene.Access(), scene.bank, bank.entries, 0,
                                         bank.entries[0].custom.asset, scene.curve)
                   .IsOk() &&
               scene.AddEntry(bank, WaveTableEntryCurve::Shared) == 1 &&
               scene.editor
                   ->SetElementReference(scene.Access(), scene.bank, bank.entries, 1,
                                         bank.entries[1].shared, scene.curve)
                   .IsOk();
    }));
    REQUIRE(scene.Rebuild());
    const WaveTableBankRef data = scene.Data();
    REQUIRE(data && data->Count() == 2);
    for (uint32 table = 0; table < 2; ++table) {
        CHECK(data->Table(table).Sample(3) == 0.0f && data->Table(table).finalValue == 0.0f);
    }
}

// File entry: 원본 bulk를 처리 설정으로 읽는다(FixedSampleRate 같은 표본률 → 원본 구간 그대로),
// Maximum 해상도는 max(4096, 원본 구간), reader 없음·원본 없음 NotReady, 손상 CorruptData.
TEST(WaveTableBank_FileEntry) {
    BankScene scene;
    REQUIRE(scene.ready);
    const float source[] = {0.0f, 0.5f, 1.0f, 0.5f, 0.0f, -0.5f, -1.0f, -0.5f};
    auto added = scene.sourceBulk.Add(FloatBytes(scene.allocator, Span<const float>(source)));
    REQUIRE(added);
    const BulkDataRef sourceRef = added.Value();
    REQUIRE(scene.Edit([&](WaveTableBank& bank) {
        bank.sampleMode = WaveTableBankSampleMode::FixedSampleRate;
        if (scene.AddEntry(bank, WaveTableEntryCurve::File) != 0) {
            return false;
        }

        WaveTableFileSource& file = bank.entries[0].file;
        file.source = sourceRef;
        file.normalize = false;
        return true;
    }));
    REQUIRE(scene.Rebuild());
    const audio::WaveTableView table = scene.Data()->Table(0);
    REQUIRE(table.count == 8);
    for (uint32 i = 0; i < 8; ++i) {
        CHECK(table.Sample(i) == source[i]);
    }

    CHECK(table.finalValue == 0.0f);

    // 원본 표본률이 다르면 ⌊구간 · sampleRate / sourceSampleRate⌋ = 8 · 48000 / 96000 = 4 표본이다.
    REQUIRE(scene.Edit([](WaveTableBank& bank) {
        bank.entries[0].file.sourceSampleRate = 96000;
        return true;
    }));
    REQUIRE(scene.Rebuild());
    CHECK(scene.Data()->Table(0).count == 4 && scene.Data()->Table(0).Sample(1) == source[2]);
    REQUIRE(scene.Edit([](WaveTableBank& bank) {
        bank.entries[0].file.sourceSampleRate = DefaultWaveTableBankSampleRate;
        return true;
    }));

    REQUIRE(scene.Edit([](WaveTableBank& bank) {
        bank.sampleMode = WaveTableBankSampleMode::FixedResolution;
        bank.resolution = WaveTableBankResolution::Maximum;
        bank.entries[0].bitDepth = WaveTableEntryBitDepth::Pcm16;
        return true;
    }));
    REQUIRE(scene.Rebuild());
    CHECK(scene.Data()->Table(0).count == 4096 &&
          scene.Data()->Table(0).bitDepth == audio::WaveTableBitDepth::Pcm16);

    // reader 없음은 NotReady다.
    CHECK(scene.Edit([&](WaveTableBank& bank) {
        return bank.RebuildTables(scene.allocator, *scene.editor, scene.Access(), nullptr, nullptr)
                   .Error() == ErrorCode::NotReady;
    }));

    // 4 byte 배수가 아닌 원본·유한하지 않은 표본은 CorruptData다.
    const uint8 odd[] = {1, 2, 3, 4, 5, 6};
    auto oddRef = scene.sourceBulk.AddCopy(Span<const uint8>(odd));
    REQUIRE(oddRef);
    REQUIRE(scene.Edit([&](WaveTableBank& bank) {
        bank.entries[0].file.source = oddRef.Value();
        return true;
    }));
    CHECK(scene.Rebuild().Error() == ErrorCode::CorruptData);
    const float nan[] = {0.0f, QuietNan()};
    auto nanRef = scene.sourceBulk.Add(FloatBytes(scene.allocator, Span<const float>(nan)));
    REQUIRE(nanRef);
    REQUIRE(scene.Edit([&](WaveTableBank& bank) {
        bank.entries[0].file.source = nanRef.Value();
        return true;
    }));
    CHECK(scene.Rebuild().Error() == ErrorCode::CorruptData);
    REQUIRE(scene.Edit([](WaveTableBank& bank) {
        bank.entries[0].file.source = BulkDataRef{};
        return true;
    }));
    CHECK(scene.Rebuild().Error() == ErrorCode::NotReady);
    // FixedSampleRate도 원본 없음은 설정 오류가 아니라 NotReady다.
    REQUIRE(scene.Edit([](WaveTableBank& bank) {
        bank.sampleMode = WaveTableBankSampleMode::FixedSampleRate;
        return true;
    }));
    CHECK(scene.Rebuild().Error() == ErrorCode::NotReady);
}

// 설정 오류: 표본률 범위 밖, 길이 하한 밖, 표본 수 0, scalar 범위 밖, entry 상한.
TEST(WaveTableBank_InvalidSettings) {
    BankScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit(
        [&](WaveTableBank& bank) { return scene.AddEntry(bank, WaveTableEntryCurve::Exp) == 0; }));
    REQUIRE(scene.Rebuild());
    const auto expectInvalid = [&](auto&& change) {
        REQUIRE(scene.Edit([&](WaveTableBank& bank) {
            bank.sampleMode = WaveTableBankSampleMode::FixedSampleRate;
            bank.sampleRate = DefaultWaveTableBankSampleRate;
            bank.entries[0].duration = 1.0f;
            bank.entries[0].scalar = 2.5f;
            change(bank);
            return true;
        }));
        CHECK(scene.Rebuild().Error() == ErrorCode::InvalidArgument);
    };

    expectInvalid([](WaveTableBank& bank) { bank.sampleRate = 0; });
    expectInvalid([](WaveTableBank& bank) { bank.sampleRate = 48001; });
    expectInvalid([](WaveTableBank& bank) { bank.entries[0].duration = 0.0f; });
    // ⌊1 · 0.5⌋ = 0 표본.
    expectInvalid([](WaveTableBank& bank) {
        bank.sampleRate = 1;
        bank.entries[0].duration = 0.5f;
    });
    expectInvalid([](WaveTableBank& bank) { bank.entries[0].scalar = 20.0f; });

    REQUIRE(scene.Edit([&](WaveTableBank& bank) {
        bank.sampleMode = WaveTableBankSampleMode::FixedResolution;
        bank.entries[0].scalar = 2.5f;
        for (uint32 i = 1; i <= MaxWaveTableBankEntries; ++i) {
            if (scene.AddEntry(bank, WaveTableEntryCurve::Linear) != i) {
                return false;
            }
        }

        return true;
    }));
    CHECK(scene.Rebuild().Error() == ErrorCode::InvalidArgument);
}

// tables bulk 왕복(두 비트 깊이·finalValue)과 손상(머리·길이·비트 깊이·NaN·표본 0개), LoadTables
// 재사용· NotReady.
TEST(WaveTableBank_TablesBulk) {
    SystemAllocator allocator;
    WaveTableBankData data(allocator);
    const float values[] = {0.0f, 0.5f, -1.0f};
    audio::WaveTableData pcm(allocator);
    audio::WaveTableData flt(allocator);
    REQUIRE(pcm.Assign(audio::WaveTableBitDepth::Pcm16, Span<const float>(values), 0.25f));
    REQUIRE(flt.Assign(audio::WaveTableBitDepth::Float, Span<const float>(values), -0.5f));
    REQUIRE(data.tables.TryPushBack(Move(pcm)));
    REQUIRE(data.tables.TryPushBack(Move(flt)));
    Array<uint8> bytes(allocator);
    REQUIRE(EncodeWaveTableBankTables(data, bytes));
    // 머리 12 + (12 + 8) + (12 + 12).
    CHECK(bytes.Size() == 56);

    auto decoded = DecodeWaveTableBankTables(
        allocator, bytes.View(), audio::WaveTableSampleMode::FixedSampleRate, 100, false);
    REQUIRE(decoded);
    const WaveTableBankData& back = *decoded.Value();
    REQUIRE(back.Count() == 2);
    CHECK(back.sampleRate == 100 && !back.bipolar &&
          back.sampleMode == audio::WaveTableSampleMode::FixedSampleRate);
    CHECK(back.Table(0).bitDepth == audio::WaveTableBitDepth::Pcm16 && back.Table(0).count == 3 &&
          back.Table(0).finalValue == 0.25f);
    CHECK(back.Table(0).Sample(2) == -1.0f && back.Table(1).Sample(1) == 0.5f &&
          back.Table(1).finalValue == -0.5f);

    const auto corrupt = [&](usize offset, uint8 value, usize extra = 0, uint8 extraValue = 0) {
        Array<uint8> broken(allocator);
        REQUIRE(broken.TryAppend(bytes.View()));
        broken[offset] = value;
        if (extra != 0) {
            broken[extra] = extraValue;
        }

        CHECK(DecodeWaveTableBankTables(allocator, broken.View(),
                                        audio::WaveTableSampleMode::FixedResolution, 0, true)
                  .Error() == ErrorCode::CorruptData);
    };

    corrupt(0, 0);
    corrupt(4, 2);
    corrupt(12, 2);
    corrupt(13, 1);
    // 두 번째 표의 Float 표본 하나를 NaN(0x7FC00000)으로.
    corrupt(47, 0x7F, 46, 0xC0);
    // finalValue NaN.
    corrupt(43, 0x7F, 42, 0xC0);
    // 첫 표(Pcm16 표본 3개 = 6 byte)의 정렬 padding(30·31)은 0이다.
    corrupt(30, 1);
    CHECK(DecodeWaveTableBankTables(allocator, bytes.View().Left(bytes.Size() - 4),
                                    audio::WaveTableSampleMode::FixedResolution, 0, true)
              .Error() == ErrorCode::CorruptData);
    // 남는 byte.
    Array<uint8> longer(allocator);
    REQUIRE(longer.TryAppend(bytes.View()));
    REQUIRE(longer.TryPushBack(uint8{0}));
    CHECK(DecodeWaveTableBankTables(allocator, longer.View(),
                                    audio::WaveTableSampleMode::FixedResolution, 0, true)
              .Error() == ErrorCode::CorruptData);
    // 표본 0개 표(빌드가 만들지 않는다 — f10c 리뷰).
    WaveTableBankData emptyData(allocator);
    audio::WaveTableData none(allocator);
    REQUIRE(none.Assign(audio::WaveTableBitDepth::Float, Span<const float>(), 0.0f));
    REQUIRE(emptyData.tables.TryPushBack(Move(none)));
    Array<uint8> emptyBytes(allocator);
    REQUIRE(EncodeWaveTableBankTables(emptyData, emptyBytes));
    CHECK(DecodeWaveTableBankTables(allocator, emptyBytes.View(),
                                    audio::WaveTableSampleMode::FixedResolution, 0, true)
              .Error() == ErrorCode::CorruptData);

    // LoadTables: tables 없음·reader 없음 NotReady, 같은 bulk는 다시 읽지 않는다.
    BankScene scene;
    REQUIRE(scene.ready);
    auto added = scene.sourceBulk.AddCopy(bytes.View());
    REQUIRE(added);
    REQUIRE(scene.Edit([&](WaveTableBank& bank) {
        if (bank.LoadTables(scene.allocator, &ReadMemoryBulk, &scene.sourceBulk).Error() !=
            ErrorCode::NotReady) {
            return false;
        }

        bank.tables = added.Value();
        if (bank.LoadTables(scene.allocator, nullptr, nullptr).Error() != ErrorCode::NotReady ||
            !bank.LoadTables(scene.allocator, &ReadMemoryBulk, &scene.sourceBulk)) {
            return false;
        }

        const WaveTableBankRef first = bank.Data();
        if (!bank.LoadTables(scene.allocator, &ReadMemoryBulk, &scene.sourceBulk).IsOk() ||
            bank.Data().Get() != first.Get() || first->Count() != 2 || !first->bipolar ||
            first->sampleRate != 0) {
            return false;
        }

        // 재생 설정이 바뀌면 다시 읽는다.
        bank.bipolar = false;
        bank.sampleMode = WaveTableBankSampleMode::FixedSampleRate;
        bank.sampleRate = 100;
        return bank.LoadTables(scene.allocator, &ReadMemoryBulk, &scene.sourceBulk).IsOk() &&
               bank.Data().Get() != first.Get() && !bank.Data()->bipolar &&
               bank.Data()->sampleRate == 100 &&
               bank.Data()->sampleMode == audio::WaveTableSampleMode::FixedSampleRate;
    }));
}

// 쿠킹: 에디터 설정으로 표를 구워 tables에 싣고, 쿠킹 패키지를 올리면 같은 표다. 에디터 객체의
// tables는 그대로 비어 있다. 설정 오류는 InvalidSetting 진단이다.
TEST(WaveTableBank_Cook) {
    BankScene scene;
    REQUIRE(scene.ready);
    // File entry는 쿠킹 bulk 원천(PackageBulkSource)에서 원본을 읽는다.
    const float source[] = {0.0f, 0.5f, 1.0f, 0.5f, 0.0f, -0.5f, -1.0f, -0.5f};
    auto sourceRef = scene.sourceBulk.Add(FloatBytes(scene.allocator, Span<const float>(source)));
    REQUIRE(sourceRef);
    REQUIRE(scene.Edit([&](WaveTableBank& bank) {
        bank.resolution = WaveTableBankResolution::R32;
        bank.bipolar = false;
        if (scene.AddEntry(bank, WaveTableEntryCurve::SinFull, WaveTableEntryBitDepth::Pcm16) !=
                0 ||
            scene.AddEntry(bank, WaveTableEntryCurve::Log) != 1 ||
            scene.AddEntry(bank, WaveTableEntryCurve::File) != 2) {
            return false;
        }

        bank.entries[2].file.source = sourceRef.Value();
        return true;
    }));
    REQUIRE(scene.Rebuild());
    const WaveTableBankRef editorData = scene.Data();
    MemoryPackageSink sink(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(scene.Cook(sink, failure));
    CHECK(scene.Edit([](WaveTableBank& bank) { return bank.tables.IsEmpty(); }));

    const WaveTableBankRef cookedData = scene.LoadCooked(sink.Bytes());
    REQUIRE(cookedData && cookedData->Count() == 3);
    CHECK(!cookedData->bipolar);
    for (uint32 table = 0; table < 3; ++table) {
        const audio::WaveTableView expected = editorData->Table(table);
        const audio::WaveTableView actual = cookedData->Table(table);
        REQUIRE(actual.count == 32 && actual.bitDepth == expected.bitDepth);
        CHECK(actual.finalValue == expected.finalValue);
        bool same = true;
        for (uint32 i = 0; i < actual.count; ++i) {
            same = same && actual.Sample(i) == expected.Sample(i);
        }

        CHECK(same);
    }

    REQUIRE(scene.Edit([](WaveTableBank& bank) {
        bank.entries[1].scalar = 0.0f;
        return true;
    }));
    MemoryPackageSink rejected(scene.allocator);
    AssetDiagnostic invalid;
    CHECK(scene.Cook(rejected, invalid).Error() == ErrorCode::InvalidArgument);
    CHECK(invalid.code == AssetDiagnosticCode::InvalidSetting && invalid.asset == scene.asset);
}

} // namespace wave_table_bank_tests_file
