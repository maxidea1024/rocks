#include <AssetDatabase/AssetBundleTags.h>

#include <AssetRuntime/PackageTags.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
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

} // namespace rocks
