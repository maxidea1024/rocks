#pragma once

#include <Base/Compiler.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Move.h>
#include <Mesh/MeshBuildSettings.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeRendererBindingContext.h>
#include <Plume/PlumeValidationRuleSet.generated.h>

// PU7a 렌더러 시험(Ribbon·Mesh·Light)이 함께 쓰는 자산 장면이다(Docs/Design/Plume/10-Renderers/
// 10.14-Pu7RibbonMeshLight.ko.md 10.14.9절). 패키지 하나에 바깥 자산(PlumeValidationRuleSet)을 두고
// 그 아래 렌더러를 만들어 편집·쿠킹 왕복한다.
namespace rocks::plume_renderer_test {

inline constexpr StringView FireEmitter = "Fire";
inline constexpr StringView RendererName = "Renderer";

struct Scene {
    Scene() noexcept {
        ready = env.Ready() && RegisterMeshTypes(env.modules).IsOk() &&
                RegisterPlumeTypes(env.modules).IsOk();
    }

    Name Of(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    // 새 패키지와 대표 자산을 만든다.
    ObjectHandle NewHolder(uint64 id, PackageKind kind) noexcept {
        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id), kind);
        if (!made) {
            return ObjectHandle{};
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        return asset_test::Make<Asset>(registry, TypeIdOf<PlumeValidationRuleSet>(), package, "");
    }

    // holder 아래 type 객체를 name으로 만든다.
    ObjectHandle NewChild(ObjectHandle holder, TypeId type, StringView name) noexcept {
        return asset_test::Make<Object>(*env.source, type, holder, name);
    }

    template <class T>
    T* Pointer(ObjectHandle handle) noexcept {
        return asset_test::Pointer<T>(*env.source, handle);
    }

    // handle의 Borrow를 얻는다. 컨테이너 live 변경(AddElement·RemoveElementAt·
    // SetElementReference·InitNewRendererDefaults)은 owner Borrow를 쥔 동안만 된다(없으면
    // InvalidArgument). 돌려준 값이 사는 동안 쥔다.
    template <class T>
    Result<Borrow<T>> Hold(ObjectHandle handle) noexcept {
        return env.source->Resolve<T>(env.source->OwnerAccess(), handle);
    }

    // 지금 패키지를 kind로 쓰고 target에 읽어 이름이 name인 객체를 돌려준다(실패면 null).
    template <class T>
    const T* RoundTrip(PackageKind kind, StringView name) noexcept {
        const PackageWriteOptions options =
            kind == PackageKind::Cooked ? asset_test::CookedOptions() : asset_test::EditorOptions();
        Array<uint8> files[1] = {asset_test::Write(env.allocator, *env.source, package, options)};
        if (files[0].IsEmpty()) {
            return nullptr;
        }

        ObjectHandle handles[1];
        if (!asset_test::LoadAll(env, *env.target, files, kind, nullptr,
                                 Span<RootRef<Object>>(&loadedRoot, 1), handles)) {
            return nullptr;
        }

        auto found = env.target->FindObject(env.target->OwnerAccess(), handles[0], name);
        return found ? asset_test::Pointer<T>(*env.target, found.Value()) : nullptr;
    }

    asset_test::AssetEnv env;
    RootRef<Package> packageRoot;
    RootRef<Object> loadedRoot;
    ObjectHandle package{};
    bool ready = false;
};

inline bool BindingIs(const PlumeAttributeBinding& binding, StringView root, StringView type,
                      PlumeBindingSource source = PlumeBindingSource::ImplicitFromSource) noexcept {
    return binding.rootName.View() == root && binding.type.View() == type &&
           binding.source == source;
}

inline PlumeRendererBindingContext FireContext(bool precise = true) noexcept {
    PlumeRendererBindingContext context;
    context.sourceEmitterName = FireEmitter;
    context.renderDefaults.preciseMotionVectors = precise;
    return context;
}

} // namespace rocks::plume_renderer_test
