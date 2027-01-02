#pragma once

#include "PackageEditing.h"

#include <AssetRuntime/BulkData.generated.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetTestFixtures/DeclaredSubobjectAssets.generated.h>
#include <AssetTestFixtures/DeclaredSubobjectAssets.h>
#include <AssetTestFixtures/TestAssets.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/SubobjectDefaultsContext.h>
#include <TestSupport/NFailAllocator.h>

// 선언 subobject를 가진 에셋의 시험 환경이다(Docs/Design/AssetSystem 5.8절). DeclaredAsset의 선언을
// 바꿔 등록할 수 있어서, 파일을 저장한 뒤 클래스가 바뀐 상황을 byte를 고치지 않고 만든다.
namespace rocks::asset_test {

using asset_fixture::DeclaredAsset;
using asset_fixture::DeclaredHolder;
using asset_fixture::DeclaredPart;
using asset_fixture::DeclaredWidePart;
using asset_fixture::NestedDeclaredAsset;

using SubobjectHook = Result<void> (*)(SubobjectDefaultsContext&) noexcept;

// DeclaredAsset을 등록하는 모양이다. 기본값은 소스에 적힌 그대로다.
struct DeclaredShape {
    // arm의 도구 이름이다.
    StringView handName = "hand";
    // 참이면 arm이 선언 subobject가 아니라 보통 참조다.
    bool withoutHand = false;
    // 참이면 arm의 타입이 DeclaredWidePart다.
    bool wideHand = false;
    // 참이면 선언의 순서가 거꾸로다.
    bool reversed = false;
    // 참이면 필드 배치가 완전하지 않다고 등록한다. 이런 타입은 클래스 기본값 레코드가 없다.
    bool incomplete = false;
    // null이 아니면 InitSubobjectDefaults 대신 부른다.
    SubobjectHook hook = nullptr;
};

// DeclaredAsset의 name 필드 id다.
inline Guid DeclaredField(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<DeclaredAsset>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

// 선언이 arm을 뺀 모양일 때의 기본값이다(body 11). target의 Soft도 비워서 소유 클래스가 정한
// Soft 참조가 사라진 경우를 겸한다.
inline Result<void> HookWithoutHand(SubobjectDefaultsContext& context) noexcept {
    if (auto set = context.With(&DeclaredAsset::body,
                                [](DeclaredPart& part) noexcept {
                                    part.level = 11;
                                    return Result<void>::Success();
                                });
        !set) {
        return set;
    }

    return context.With(&DeclaredAsset::target,
                        [](asset_fixture::TestSoftDefaultPart& part) noexcept {
                            return part.target.TryAssign(AssetId{}, StringView());
                        });
}

// arm의 기본값만 22에서 33으로 바꾼 것이다.
inline Result<void> HookWithOtherHand(SubobjectDefaultsContext& context) noexcept {
    if (auto set = DeclaredAsset::InitSubobjectDefaults(context); !set) {
        return set;
    }

    return context.With(&DeclaredAsset::arm, [](DeclaredPart& part) noexcept {
        part.level = 33;
        return Result<void>::Success();
    });
}

// target의 Soft 기본값을 DeclaredSoftTarget에서 이것으로 바꾼 것이다.
inline constexpr AssetId OtherSoftTarget{Guid{0x50F7DEF000000000ull, 0x3ull}};

inline Result<void> HookWithOtherSoft(SubobjectDefaultsContext& context) noexcept {
    if (auto set = DeclaredAsset::InitSubobjectDefaults(context); !set) {
        return set;
    }

    return context.With(&DeclaredAsset::target,
                        [](asset_fixture::TestSoftDefaultPart& part) noexcept {
                            return part.target.TryAssign(OtherSoftTarget, StringView());
                        });
}

// 살아 있는 객체에는 기본값을 주지만 레코드를 만들 때는 실패한다. 그래서 클래스 기본값이 Failed다.
inline Result<void> HookWithoutRecord(SubobjectDefaultsContext& context) noexcept {
    return context.Transaction() == nullptr ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                            : DeclaredAsset::InitSubobjectDefaults(context);
}

// 패키지 정책 Registry 하나와 그 타입이다.
struct DeclaredEnv {
    explicit DeclaredEnv(DeclaredShape shape = {}) noexcept : types(allocator), names(allocator) {
        ready_ = names.Initialize().IsOk() && RegisterTypes(shape);
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        // 참조 테이블은 할당에 실패해도 trace로 도는 최적화다. 할당 실패 시험이 실패를 빠짐없이
        // 가리도록 만들지 않는다.
        options.referenceTables = false;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, objects, types,
                                                       ContextId{0x4445434cull, 1}, options);
        if (made) {
            registry = Move(made.Value());
        }
    }

    bool Ready() const noexcept {
        return ready_ && registry.Get() != nullptr;
    }

    ObjectAccessContext Access() const noexcept {
        return registry->OwnerAccess();
    }

    SystemAllocator allocator;
    // Registry와 그 객체의 할당이다. 할당 실패 시험만 실패시킨다.
    test::NFailAllocator objects{allocator};
    TypeRegistry types;
    NamePool names;
    UniquePtr<ObjectRegistry> registry;

private:
    template <class T>
    bool Add() noexcept {
        return GeneratedType<T>::Register(types).IsOk();
    }

    bool RegisterTypes(const DeclaredShape& shape) noexcept {
        // 패키지 로드가 관찰하는 BulkDataRef도 등록해야 한다(미등록이면 읽기가 NotFound다).
        return Add<BulkDataRef>() && Add<Asset>() && Add<Package>() &&
               Add<asset_fixture::TestSoftDefaultPart>() && Add<DeclaredPart>() &&
               Add<DeclaredWidePart>() && AddDeclaredAsset(shape) && Add<DeclaredHolder>() &&
               Add<NestedDeclaredAsset>();
    }

    bool AddDeclaredAsset(const DeclaredShape& shape) noexcept {
        const Guid hand = DeclaredField("arm");
        TypeSchema schema = GeneratedType<DeclaredAsset>::Schema();
        RuntimeTypeOps ops = GeneratedType<DeclaredAsset>::Ops();
        Array<FieldSchema> fields(allocator);
        Array<SubobjectSchema> subobjects(allocator);
        Array<RuntimeSubobjectOps> subobjectOps(allocator);
        if (!fields.TryAppend(schema.fields)) {
            return false;
        }

        for (FieldSchema& field : fields) {
            if (field.id != hand) {
                continue;
            }

            field.toolName = Span<const char>(shape.handName.Data(), shape.handName.ByteCount());
            if (shape.wideHand) {
                field.value.type = GeneratedType<DeclaredWidePart>::Id();
            }
        }

        for (usize position = 0; position < schema.subobjects.Size(); ++position) {
            const usize index = shape.reversed ? schema.subobjects.Size() - 1 - position : position;
            SubobjectSchema entry = schema.subobjects[index];
            if (entry.id == hand) {
                if (shape.withoutHand) {
                    continue;
                }

                if (shape.wideHand) {
                    entry.type = GeneratedType<DeclaredWidePart>::Id();
                }
            }

            if (!subobjects.TryPushBack(entry) ||
                !subobjectOps.TryPushBack(ops.subobjects[index])) {
                return false;
            }
        }

        schema.fields = fields.View();
        schema.subobjects = subobjects.View();
        ops.subobjects = subobjectOps.View();
        if (shape.incomplete) {
            ops.completeFieldLayout = false;
        }

        if (shape.hook != nullptr) {
            ops.initSubobjectDefaults = shape.hook;
        } else if (shape.withoutHand) {
            ops.initSubobjectDefaults = &HookWithoutHand;
        }

        return types.Register(schema, Move(ops)).IsOk();
    }

    bool ready_ = false;
};

// 살아 있는 에셋 하나다. root는 패키지를 붙잡는다.
struct DeclaredLive {
    RootRef<Object> root;
    ObjectHandle asset{};
    // 읽은 것이면 읽기 전용으로 열렸는지다.
    bool readOnly = false;
};

// type의 새 에셋을 편집기가 만드는 길(NewPackage와 NewRepresentativeAsset)로 만든다.
inline Result<void> NewDeclared(DeclaredEnv& env, AssetId id, TypeId type,
                                DeclaredLive& live) noexcept {
    ConstructionContext transaction(*env.registry, env.Access());
    auto package = NewPackage(transaction, id, PackageKind::Editor);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto asset = NewRepresentativeAsset(transaction, package.Value(), type);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto root = transaction.Commit();
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    live.root = Move(root.Value());
    live.asset = asset.Value();
    return Result<void>::Success();
}

// bytes를 env에 읽어 공개한다.
inline Result<void> LoadDeclared(DeclaredEnv& env, const Array<uint8>& bytes, PackageKind kind,
                                 DeclaredLive& live, AssetDiagnostic* failure = nullptr) noexcept {
    PackageLoadState state(env.allocator, *env.registry, env.types, env.Access(),
                           LoadOptions(kind));
    if (auto prepared = state.Prepare(Copy(env.allocator, bytes.View()), failure); !prepared) {
        return prepared;
    }

    live.readOnly = state.IsReadOnly();
    ConstructionContext transaction(*env.registry, env.Access());
    PackageLoadState* states[1] = {&state};
    ObjectHandle handles[1];
    if (auto made = InstantiatePackages(transaction, states, nullptr, handles, failure); !made) {
        return made;
    }

    auto root = transaction.Commit();
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    live.root = Move(root.Value());
    auto asset = env.registry->FindObject(env.Access(), live.root.Handle(), StringView());
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    live.asset = asset.Value();
    return Result<void>::Success();
}

inline Array<uint8> WriteDeclared(DeclaredEnv& env, const DeclaredLive& live, PackageKind kind,
                                  AssetDiagnostic* failure = nullptr) noexcept {
    return Write(env.allocator, *env.registry, live.root.Handle(),
                 kind == PackageKind::Cooked ? CookedOptions() : EditorOptions(), failure);
}

// 타입 판정 없이 구조만 읽는다.
inline Result<PackageContents> ReadStructure(Allocator& allocator, const Array<uint8>& bytes,
                                             PackageKind kind,
                                             AssetDiagnostic* failure = nullptr) noexcept {
    PackageReadOptions options;
    options.expectedKind = kind;
    options.engineVersion = TestEngineVersion;
    return ReadPackage(allocator, bytes.View(), options, failure);
}

// exports에서 name의 자리다(없으면 exports 크기).
inline usize FindExport(const Array<PackageExportEntry>& exports, StringView name) noexcept {
    usize index = 0;
    while (index < exports.Size() && !(exports[index].name == name)) {
        ++index;
    }

    return index;
}

inline DeclaredAsset* DeclaredOf(DeclaredEnv& env, const DeclaredLive& live) noexcept {
    return Pointer<DeclaredAsset>(*env.registry, live.asset);
}

inline asset_fixture::TestSoftDefaultPart* TargetOf(DeclaredEnv& env,
                                                    const DeclaredLive& live) noexcept {
    const DeclaredAsset* asset = DeclaredOf(env, live);
    return asset == nullptr
               ? nullptr
               : Pointer<asset_fixture::TestSoftDefaultPart>(*env.registry, asset->target.Handle());
}

inline DeclaredPart* PartOf(DeclaredEnv& env, ObjectHandle handle) noexcept {
    return Pointer<DeclaredPart>(*env.registry, handle);
}

// handle이 클래스 선언으로 생긴 객체인지다.
inline bool IsDeclaredObject(DeclaredEnv& env, ObjectHandle handle) noexcept {
    auto origin = env.registry->GetOrigin(env.Access(), handle);
    return origin && origin.Value() == ObjectOrigin::ClassSubobject;
}

} // namespace rocks::asset_test
