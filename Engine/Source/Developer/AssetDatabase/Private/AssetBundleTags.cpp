#include <AssetDatabase/AssetBundleTags.h>

#include <AssetRuntime/PackageTags.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Text/StringBuilder.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ReflectionText/TextVisit.h>
#include "TagFieldWalk.h"

// bundle 태그 수집 구현이다(Docs/Design/AssetSystem 10.2절 "A4e 구현 세부" — A4e2b). 순회
// 이벤트로 경로의 필드 단계를 쌓고, 소프트 참조 값마다 그 단계들의 목록 교집합으로 태그를 만든다.
namespace rocks {

namespace {

// 태그 키·값 한 줄의 인라인 byte 수다(넘으면 allocator로 자란다).
constexpr usize BundleTagBytes = 128;

// 필드가 스스로 bundle 대상인지다(목록이 있거나 내용 값 — InstancedStruct의 담긴 struct,
// PropertyBag 배치 struct의 struct 멤버가 자기 목록을 가질 수 있다, 리플렉션 B9n4).
bool FieldCarriesBundles(const FieldSchema& field) noexcept {
    return FieldAssetBundles(field).Size() != 0 ||
           ValueKindHoldsContent(FieldTargetType(field).kind);
}

// list(쉼표 목록)에 name이 있는지다.
bool ListContains(Span<const char> list, StringView name) noexcept {
    usize start = 0;
    for (usize end = 0; end <= list.Size(); ++end) {
        if (end < list.Size() && list[end] != ',') {
            continue;
        }

        if (StringView(list.Data() + start, end - start) == name) {
            return true;
        }

        start = end + 1;
    }

    return false;
}

class BundleVisitor final : public FieldPathVisitor {
public:
    BundleVisitor(Allocator& allocator, AssetTagSink& sink) noexcept
        : FieldPathVisitor(allocator), allocator_(allocator), sink_(sink) {
    }

protected:
    // null 아닌 소프트 참조면 실효 bundle(경로 목록들의 교집합)마다 태그를 더한다. Map 키도
    // 구성원이다(UE도 키를 순회한다).
    Result<void> OnValue(const FieldValue& value) noexcept override {
        if (value.kind != ValueKind::SoftObjectReference || value.guid == Guid{}) {
            return Result<void>::Success();
        }

        // 목록이 있는 첫 단계다(비면 제한 없음).
        Span<const char> first;
        for (const Step& step : Path()) {
            if (step.editorOnly) {
                return Result<void>::Success();
            }

            if (first.Size() == 0) {
                first = FieldAssetBundles(*step.field);
            }
        }

        if (first.Size() == 0) {
            return Result<void>::Success();
        }

        usize start = 0;
        for (usize end = 0; end <= first.Size(); ++end) {
            if (end < first.Size() && first[end] != ',') {
                continue;
            }

            const StringView name(first.Data() + start, end - start);
            start = end + 1;
            bool everywhere = true;
            for (const Step& step : Path()) {
                const Span<const char> bundles = FieldAssetBundles(*step.field);
                everywhere = everywhere && (bundles.Size() == 0 || ListContains(bundles, name));
            }

            if (!everywhere) {
                continue;
            }

            StringBuilder<BundleTagBytes> key(allocator_);
            StringBuilder<BundleTagBytes> member(allocator_);
            if (auto made = key.TryAppendFormat("{}{}", AssetBundleTagPrefix, name); !made) {
                return made;
            }

            if (auto made = member.TryAppendFormat("{}", AssetId{value.guid}); !made) {
                return made;
            }

            if (auto added = sink_.Add(key.View(), member.View()); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

private:
    Allocator& allocator_;
    AssetTagSink& sink_;
};

// object의 값을 순회해 태그를 더한다(타입이 bundle 대상을 담을 수 있을 때 부른다).
Result<void> VisitBundles(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle object, Allocator& allocator, AssetTagSink& sink) noexcept {
    BundleVisitor visitor(allocator, sink);
    reflection_text::TextCodecOptions options;
    // 저장되는 값만 본다(Report는 Transient만 뺀다 — EditorOnly는 수집기가 경로로 거른다). 텍스트
    // 꼴이 없는 필드(접근기 없는 Opaque — 리플렉션 소프트 참조를 담지 않는다)는 건너뛴다: 그런
    // 필드가 있는 에셋도 저장된다(A4e2b 리뷰 필수).
    options.use = reflection_text::TextUse::Report;
    options.skipFieldsWithoutText = true;
    const auto target = reflection_text::AssignmentTarget::Live(registry, access, object);
    return reflection_text::VisitValues(target, visitor, options);
}

// 쿠킹 패키지에서 빠지는 클래스 표지다(패키지 writer의 쿠킹 쓰기와 같다).
constexpr uint32 CookUnsaveableTypeFlags =
    UnsaveableTypeFlags | static_cast<uint32>(TypeFlags::EditorOnly);

// 바깥 객체 사슬의 한 단계다(패키지 순회).
struct OuterFrame {
    ObjectHandle object{};
    bool excluded = false;
};

} // namespace

Result<void> CollectAssetBundleTags(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle object, Allocator& allocator,
                                    AssetTagSink& sink) noexcept {
    auto type = registry.AcquireType(access, object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    auto carries = TypeMayCarryField(type.Value(), FieldCarriesBundles, allocator);
    if (!carries || !carries.Value()) {
        return carries ? Result<void>::Success() : Result<void>::Failure(carries.Error());
    }

    return VisitBundles(registry, access, object, allocator, sink);
}

Result<void> CollectPackageBundleTags(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle package, Allocator& allocator,
                                      AssetTagSink& sink) noexcept {
    Array<ObjectHandle> inners(allocator);
    if (auto collected = registry.CollectInners(access, package, InnerOrder::DepthFirst, inners);
        !collected) {
        return collected;
    }

    // 타입마다 한 번만 판정한다(레벨은 같은 클래스의 객체가 많다).
    HashMap<TypeId, bool> carriers(allocator);
    Array<OuterFrame> path(allocator);
    if (auto pushed = path.TryPushBack(OuterFrame{package, false}); !pushed) {
        return pushed;
    }

    for (ObjectHandle inner : inners) {
        auto outer = registry.GetOuter(access, inner);
        if (!outer) {
            return Result<void>::Failure(outer.Error());
        }

        // DepthFirst 순서라 outer는 언제나 경로 위에 있다(맨 아래는 패키지).
        while (!(path[path.Size() - 1].object == outer.Value())) {
            (void)path.TryPopBack();
            ROCKS_ASSERT(!path.IsEmpty());
        }

        auto type = registry.AcquireType(access, inner);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        bool excluded = path[path.Size() - 1].excluded;
        if (!excluded) {
            auto unsaveable =
                IsUnsaveableObject(registry, access, inner, type.Value(), CookUnsaveableTypeFlags);
            if (!unsaveable) {
                return Result<void>::Failure(unsaveable.Error());
            }

            excluded = unsaveable.Value();
        }

        if (auto pushed = path.TryPushBack(OuterFrame{inner, excluded}); !pushed) {
            return pushed;
        }

        if (excluded) {
            continue;
        }

        const TypeId typeId = type.Value().Id();
        const bool* known = carriers.Find(typeId);
        bool carries = known != nullptr && *known;
        if (known == nullptr) {
            auto judged = TypeMayCarryField(type.Value(), FieldCarriesBundles, allocator);
            if (!judged) {
                return Result<void>::Failure(judged.Error());
            }

            carries = judged.Value();
            if (auto inserted = carriers.Insert(typeId, bool{carries}); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        if (!carries) {
            continue;
        }

        if (auto visited = VisitBundles(registry, access, inner, allocator, sink); !visited) {
            return visited;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
