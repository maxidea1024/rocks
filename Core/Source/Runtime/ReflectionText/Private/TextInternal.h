#pragma once

#include <Core/Containers/OrderedSet.h>
#include <Object/DetachedPath.h>
#include <ReflectionText/TextValue.h>

// ReflectionText 구현 안에서만 쓰는 도우미다(리플렉션 B9i3b).
namespace rocks::reflection_text::detail {

// 값 텍스트 하나의 해석 실패다(진단 종류와 사람이 읽는 설명 — 정적 문자열).
struct ScalarFailure {
    TextDiagnosticCode code = TextDiagnosticCode::InvalidValue;
    StringView message;
};

// 진단을 하나 남기고 Success(false)를 돌려준다(진단 할당 실패는 그 오류).
inline Result<bool> Report(TextCodecContext& context, TextDiagnosticCode code, TextSource source,
                           StringView path, StringView message) noexcept {
    auto added = context.Diagnostics().Add(code, source, path, message);
    if (!added) {
        return Result<bool>::Failure(added.Error());
    }

    return Result<bool>::Success(false);
}

// 단일 값 텍스트 하나를 out에 읽는다(입력 byte는 세지 않는다 — 호출자가 센다). 반환이 false면
// failure에 진단 종류·설명을 쓰고 진단은 남기지 않는다(호출자가 남긴다 — 경로 key hook은 경로
// 진단 하나로 보고한다).
Result<bool> ParseScalarCore(TextCodecContext& context, const TextScalarType& type, StringView text,
                             FieldValue& out, ScalarFailure& failure) noexcept;

// value를 숨김이 아닌 열거자로 나타낼 수 없는지(숨김 열거자를 썼는지) 본다. 보통 enum은 그 값의
// 열거자가 Hidden이면, Flags enum은 숨김이 아닌 열거자의 OR로 덮을 수 없는 비트가 남으면 참이다.
bool UsesHiddenEnumerator(const EnumSchema& schema, int64 value) noexcept;

// text가 ASCII 대소문자 무시로 word와 같은지다.
bool TextEqualsIgnoringCase(StringView text, StringView word) noexcept;

// 목록 안 키 중복 판정이다(Set 원소·Map 키 — 명령행 목록과 JSON 배열·객체가 같이 쓴다). Name은
// pool 비교 규칙(Name ==), 그 밖은 값의 정규 텍스트(String은 byte 그대로)로 본다.
class KeySet {
public:
    explicit KeySet(Allocator& allocator) noexcept : names_(allocator), texts_(allocator) {
    }

    // key를 더한다. 이미 있으면 false다. 오류: 할당 실패, 정규 텍스트를 쓰지 못함.
    Result<bool> Add(TextCodecContext& context, const TextScalarType& type,
                     const FieldValue& key) noexcept;

private:
    OrderedSet<Name> names_;
    OrderedSet<String> texts_;
};

// 목록 하나의 원소 수 한도를 본다(options.maxElements → 필드 MaxElements → StaticArray는 정확히
// N). 넘으면 진단(OutOfRange·InvalidValue)을 남기고 false다.
Result<bool> CheckElementCount(TextCodecContext& context, const FieldSchema& field, usize count,
                               TextSource source, StringView pathText) noexcept;

// 바이트 배열(`Array<uint8>` 필드·멤버 통째 — Docs/Design/CurveData/README.ko.md D18, CV4)의 값
// 텍스트는 명령행·JSON 모두 RFC 4648 Base64 문자열 하나다(Core/Encoding/Base64.h — 엄격: 4의 배수
// 길이·'=' 패딩·공백 없음, 빈 텍스트는 빈 배열). text를 풀어 out을 원소 목록(UInt8 FieldValue)으로
// 채운다. Base64가 아니면 InvalidValue, 원소 수 한도(CheckElementCount)를 넘으면 그 진단을 남기고
// false다.
Result<bool> ParseByteList(TextCodecContext& context, const FieldSchema& field, StringView text,
                           TextSource source, StringView pathText, TextValue& out) noexcept;

// bytes의 Base64 텍스트를 out 끝에 붙인다(빈 배열은 아무것도 붙이지 않는다).
Result<void> AppendByteText(Allocator& allocator, Span<const uint8> bytes, String& out) noexcept;

// 목록 원소 하나를 escape해 out 뒤에 붙인다(TextList — key면 `:`도 escape, last가 아니면 다음
// 구분자와 escape 쌍이 되는 `\`로 끝나는 원소는 Unsupported).
Result<void> AppendListItem(StringView text, bool key, bool last, String& out) noexcept;

// ---- PropertyBag 텍스트(리플렉션 B9n3b — Docs/Design/ReflectionExtensions.ko.md 28.5절,
// TextPropertyBag.cpp) ----

// 자리의 값(필드·원소·Map 값)이 PropertyBag인지다.
bool IsBagSlot(const TextSlot& slot) noexcept;

// 종류가 대상 type id(`<>` 안 — enum·struct·클래스)를 요구하는지다.
bool BagTypeNeedsObject(PropertyBagPropertyType type) noexcept;

// 형식 철자의 종류 단어(`Int32`·`Enum` …)와 컨테이너 단어(`Array`·`Set`·`Map`)다(None이면 빈 view).
StringView BagTypeWord(PropertyBagPropertyType type) noexcept;
StringView BagContainerWord(PropertyBagContainerType container) noexcept;

// 종류·컨테이너 단어를 읽는다(ASCII 대소문자 무시). 모르는 단어면 false다.
bool ParseBagTypeWord(StringView word, PropertyBagPropertyType& out) noexcept;
bool ParseBagContainerWord(StringView word, PropertyBagContainerType& out) noexcept;

// 대상 텍스트(도구 이름 또는 36자·32자 TypeId — enum은 TypeId만)를 종류에 맞는 등록 레코드의 ID로
// 읽는다. false면 failure에 진단 종류(등록 안 됨 UnknownType, 종류가 다름·enum 이름 InvalidValue)를
// 쓴다. 오류: 조회 오류(ShuttingDown 등).
Result<bool> ResolveBagObject(TextCodecContext& context, PropertyBagPropertyType type,
                              StringView text, TypeId& out, ScalarFailure& failure) noexcept;

// 대상 텍스트를 out 뒤에 붙인다(도구 이름이 있으면 그 이름, 없으면 — enum·수동 등록 — TypeId).
// 오류: 대상 조회 오류, 붙이기 실패.
Result<void> AppendBagObject(TextCodecContext& context, PropertyBagPropertyType type, TypeId id,
                             String& out) noexcept;

// 서술 하나의 형식 철자(`Map<Name,Enum<…>>` 꼴)를 out 뒤에 붙인다.
Result<void> AppendBagSpelling(TextCodecContext& context, const PropertyBagPropertyDesc& desc,
                               String& out) noexcept;

// 단일 값 서술(컨테이너·Struct가 아님)의 단일 값 형식이다. enum이면 enum lease를 돌려주고
// out.enumSchema가 그 lease를 가리킨다(lease를 쥔 동안만 쓴다). 오류: Struct·None은
// InvalidArgument, enum 조회 오류.
Result<TypeLease> BagScalarType(TextCodecContext& context, const PropertyBagPropertyDesc& desc,
                                TextScalarType& out) noexcept;

// 서술 이름 규칙(IsPropertyBagNameValid)과 같은 이름(ASCII 대소문자 무시) 중복을 본다. false면
// failure에 InvalidValue를 쓴다.
Result<bool> CheckBagDescNames(Span<const PropertyBagPropertyDesc> descs,
                               ScalarFailure& failure) noexcept;

// 명령행 값 텍스트 `bag(…)`를 out(모양 PropertyBag)으로 읽는다. 진단을 남기면 false이고 out은
// Reset이다. 오류: 할당 실패, 조회 오류(그때도 out은 Reset이다).
Result<bool> ParseBagText(TextCodecContext& context, StringView text, TextSource source,
                          StringView pathText, TextValue& out) noexcept;

// descs(와 values — 비어 있으면 값 없음, 아니면 descs와 같은 수)를 `bag(…)` 텍스트로 out 뒤에
// 붙인다. 오류: 수 불일치 InvalidArgument, 형식 철자·값 텍스트를 쓰지 못함, 붙이기 실패.
Result<void> FormatBagText(TextCodecContext& context, Span<const PropertyBagPropertyDesc> descs,
                           Span<const FieldValue> values, String& out) noexcept;

// 경로 단계 하나의 스키마 범위다: 클래스(lease)의 필드나 struct(view)의 멤버.
struct SchemaScope {
    const TypeLease* lease = nullptr;
    StructView view{};

    const TypeSchema& Schema() const noexcept {
        return lease ? lease->Schema() : view.Schema();
    }

    usize FieldIndex(Guid id) const noexcept {
        return lease ? lease->FieldIndex(id) : view.FieldIndex(id);
    }

    const EnumSchema* FieldEnum(usize index) const noexcept {
        return lease ? lease->FieldEnum(index) : view.FieldEnum(index);
    }

    const EnumSchema* FieldKeyEnum(usize index) const noexcept {
        return lease ? lease->FieldKeyEnum(index) : view.FieldKeyEnum(index);
    }

    StructView FieldStruct(usize index) const noexcept {
        return lease ? lease->FieldStruct(index) : view.FieldStruct(index);
    }
};

// 게시된 객체의 getter 최상위 필드(Docs/Design/ChangeNotification.ko.md CN-D25)를 한 번 분리해
// walker의 시작 위치를 그 상자로 바꾼다 — 원소마다 경로 읽기를 하면 원소마다 getter가 값 전체를
// 복사한다. 소멸 때 시작 위치를 되돌린다(상자를 놓기 전에). getter가 없거나 객체 시작 위치가 아니면
// 아무것도 하지 않는다.
class GetterFieldScope {
public:
    explicit GetterFieldScope(Allocator& allocator) noexcept : box_(allocator) {
    }

    ~GetterFieldScope() {
        if (root_) {
            *root_ = saved_;
        }
    }

    GetterFieldScope(const GetterFieldScope&) = delete;
    GetterFieldScope& operator=(const GetterFieldScope&) = delete;

    // scope(객체 타입의 최상위 — lease가 있다)의 index번째 필드를 path(그 필드 한 단계)로 본다.
    // 분리 실패는 그 오류다(root는 그대로).
    Result<void> Enter(ObjectRegistry& registry, const ObjectAccessContext& access,
                       PathTarget& root, const SchemaScope& scope, usize index,
                       PropertyPath path) noexcept {
        if (!scope.lease || root.GetKind() != PathTarget::Kind::Object) {
            return Result<void>::Success();
        }

        const RuntimeFieldOps* ops = scope.lease->FieldOps(index);
        if (!ops || !ops->getter) {
            return Result<void>::Success();
        }

        if (auto detached = PathDetach(registry, access, root, path, box_); !detached) {
            return detached;
        }

        saved_ = root;
        root_ = &root;
        root = PathTarget::Value(box_);
        return Result<void>::Success();
    }

private:
    DetachedValue box_;
    PathTarget* root_ = nullptr;
    PathTarget saved_{ObjectHandle{}};
};

} // namespace rocks::reflection_text::detail
