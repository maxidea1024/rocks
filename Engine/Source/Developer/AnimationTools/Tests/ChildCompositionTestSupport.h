#pragma once

#include <Animation/Tests/CompositionTestSupport.h>

#include <AnimationTools/ChildAnimationComposition.h>
#include <Animation/Composition/AnimationCompositionSubstitution.generated.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

// 파생 컴포지션 시험이 함께 쓰는 것이다(Docs/Design/AnimationComposition 14.8절).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::child_composition_test {

using namespace rocks::composition_test;

inline constexpr uint64 ChildPackageId = 0x8110;
inline constexpr uint64 HeavyPackageId = 0x8111;
inline constexpr uint64 QuickPackageId = 0x8112;
inline constexpr uint64 OtherPackageId = 0x8113;

// 부모에서 복사하지 않는 필드다. 에셋 id는 에셋마다 다르다.
inline bool IsOwnField(StringView name) noexcept {
    return name == "assetId_" || name == "parent" || name == "substitutions" ||
           name == "previewMesh";
}

// 두 객체의 필드를 하나씩 견준다. 필드가 늘어도 여기서 견준다.
template <class Owner>
struct ContentComparer {
    template <class T>
    void Field(StringView name, const T& value) noexcept {
        if (IsOwnField(name)) {
            return;
        }

        const auto offset =
            reinterpret_cast<const uint8*>(&value) - reinterpret_cast<const uint8*>(&left);
        const T& other =
            *reinterpret_cast<const T*>(reinterpret_cast<const uint8*>(&right) + offset);
        ++count;
        if (!Same(value, other)) {
            different = name;
        }
    }

    static bool Same(const AnimationCompositionBlend& a,
                     const AnimationCompositionBlend& b) noexcept {
        ContentComparer<AnimationCompositionBlend> comparer{a, b};
        GeneratedType<AnimationCompositionBlend>::VisitFields(a, comparer);
        return comparer.different.IsEmpty();
    }

    template <class T>
    static bool Same(const ObjectRef<T>& a, const ObjectRef<T>& b) noexcept {
        return a.Handle() == b.Handle();
    }

    template <class T>
    static bool Same(const ObjectRefArray<T>& a, const ObjectRefArray<T>& b) noexcept {
        bool isSame = a.Size() == b.Size();
        for (usize at = 0; isSame && at < a.Size(); ++at) {
            isSame = a.View()[at] == b.View()[at];
        }

        return isSame;
    }

    static bool Same(const Array<ClipEvent>& a, const Array<ClipEvent>& b) noexcept {
        return SameEvents(a.View(), b.View());
    }

    template <class T>
    static bool Same(const T& a, const T& b) noexcept {
        return rocks::detail::SameValue(a, b);
    }

    const Owner& left;
    const Owner& right;
    StringView different{};
    uint32 count = 0;
};

// 내용이 다른 첫 필드의 이름이다. 모두 같으면 비어 있다.
inline StringView DifferentField(const AnimationComposition& a,
                                 const AnimationComposition& b) noexcept {
    ContentComparer<AnimationComposition> comparer{a, b};
    GeneratedType<AnimationComposition>::VisitFields(a, comparer);
    return comparer.count == 0 ? StringView("no fields") : comparer.different;
}

// child에 source를 target으로 바꾸는 항목을 더한다. 항목을 더하고 고치는 동안 child를 빌린다.
inline bool AddSubstitution(ObjectRegistry& registry, ObjectHandle child, AssetId source,
                            ObjectHandle target) noexcept {
    return asset_test::WithBorrow<AnimationComposition>(
        registry, child, [&](AnimationComposition& value) noexcept {
            const ObjectAccessContext access = registry.OwnerAccess();
            auto& items = value.substitutions;
            const auto added = registry.AddElement(access, child, items);
            return added && items[added.Value()].source.TryAssign(source, StringView()) &&
                   registry.SetElementReference(access, child, items, added.Value(),
                                                items[added.Value()].target, target);
        });
}

// 부모(scene.composition)와 그 자식, 대신 쓸 클립 둘이다. heavy는 2초이고 배율이 −0.5, quick은
// 0.1초이고 배율이 4다.
struct ChildScene {
    explicit ChildScene(asset_test::AssetEnv& env) noexcept : ChildScene(env, *env.source) {
    }

    ChildScene(asset_test::AssetEnv& env, ObjectRegistry& owner) noexcept
        : scene(env, owner), registry(owner), issues(env.allocator) {
        ready = scene.ready && scene.Create<AnimationComposition>(ChildPackageId, child) &&
                scene.SetSkeleton(child.object, Child(), scene.skeleton.object) &&
                scene.CreateClip(HeavyPackageId, 60, -0.5f, heavy) &&
                scene.CreateClip(QuickPackageId, 3, 4.0f, quick) &&
                SetParent(scene.composition.object);
    }

    AnimationComposition* Child() noexcept {
        return asset_test::Pointer<AnimationComposition>(registry, child.object);
    }

    bool SetParent(ObjectHandle parent) noexcept {
        return registry.SetReference(registry.OwnerAccess(), child.object, Child()->parent, parent)
            .IsOk();
    }

    bool Replace(const SceneAsset& source, ObjectHandle target) noexcept {
        return AddSubstitution(registry, child.object, scene.Clip(source)->Id(), target);
    }

    // 합친 내용으로 read(const AnimationComposition&)를 부른다. read는 아무것도 돌려주지 않는다.
    template <class Body>
    Result<void> Read(Body&& body) noexcept {
        issues.Clear();
        return ReadMergedAnimationComposition(
            registry, registry.OwnerAccess(), child.object,
            AnimationCompositionReader::CreateLambda(
                [&body](const AnimationComposition& merged) noexcept {
                    body(merged);
                    return Result<void>::Success();
                }),
            &issues);
    }

    bool HasIssue(usize at, AnimationCompositionIssue issue,
                  uint32 index = AnimationCompositionNoIndex,
                  uint32 related = AnimationCompositionNoIndex) const noexcept {
        return at < issues.Size() && issues[at].issue == issue && issues[at].index == index &&
               issues[at].related == related &&
               issues[at].code == AssetDiagnosticCode::InvalidAnimationComposition;
    }

    CompositionScene scene;
    ObjectRegistry& registry;
    SceneAsset child;
    SceneAsset heavy;
    SceneAsset quick;
    Array<AnimationCompositionDiagnostic> issues;
    bool ready = false;
};

} // namespace rocks::child_composition_test

#endif // ROCKS_WITH_EDITOR_DATA
