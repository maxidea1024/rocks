#pragma once

#include <AssetRuntime/LocalizedAssetRedirects.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EngineAssets/AssetCultureGroupSettings.h>
#include <Localization/CultureTag.h>
#include <Meta/TypeSchema.h>

// 에셋 그룹과 그룹마다 고른 언어의 상태다(Docs/Design/Localization 6.5절 "LZ11 구현 규칙").
// EngineAssetsSubsystem이 하나 쥐고, 값을 바꾼 뒤 해석 표를 다시 짓고 나서 Commit하거나, 짓지
// 못하면 Revert한다. 해석 표와 텍스트 언어는 모른다. 게임 스레드에서만 쓴다.
//
// 사용 예:
//   AssetCultureGroups groups(allocator);
//   if (auto read = groups.Initialize(settings, types, false); !read) { return read; }
//   Array<AssetTypeCulture> rows(allocator);
//   ... groups.AppendTypeCultures(rows) → AssetManager::SetAssetCulture ...
//   groups.Commit();
namespace rocks {

class TypeRegistry;

namespace engine_assets_detail {

class ROCKS_ENGINEASSETS_API AssetCultureGroups {
public:
    // 찾지 못한 그룹의 색인이다.
    static constexpr usize NotFoundIndex = IndexNone;

    explicit AssetCultureGroups(Allocator& allocator) noexcept;

    // settings의 그룹을 읽고 타입 이름을 types에서 푼다. ignoresCultures면 지금 cultures 값을 쓰지
    // 않고 기억만 한다(명령줄 `--culture=` — 그 뒤 바뀐 값은 쓴다). 앞 내용은 버린다.
    // 오류(Error 로그를 남기고 그룹이 없는 상태가 된다): 빈 이름·같은 이름·빈 타입(`none`)·두 번
    // 적은 타입 InvalidArgument, ParseClassReferenceText의 오류, 할당 실패.
    Result<void> Initialize(const AssetCultureGroupSettings& settings, TypeRegistry& types,
                            bool ignoresCultures) noexcept;

    // 바뀐 cultures를 읽는다. 마지막으로 본 값과 달라진 그룹만 다시 정하므로 SetCulture로 고른 값은
    // 그 그룹의 설정이 바뀔 때까지 남는다. 모르는 그룹·같은 그룹의 둘째 줄·쓸 수 없는 언어는
    // Warning 뒤 그 줄만 뺀다. 할당 실패는 Error 뒤 지금 값을 둔다.
    void ApplySettings(const AssetCultureGroupSettings& settings) noexcept;

    // group의 색인이다(ASCII 대소문자 무시, 없으면 NotFoundIndex).
    usize Find(StringView group) const noexcept;
    // 그룹의 언어를 정한다(빈 태그면 화면 언어를 따른다).
    void SetCulture(usize index, const CultureTag& culture) noexcept;
    // 그룹의 언어다(빈 태그면 화면 언어를 따른다).
    const CultureTag& Culture(usize index) const noexcept;

    // Commit 뒤에 바뀐 그룹이 있는지다.
    bool HasChanges() const noexcept;
    // 바뀐 값을 확정하고 그룹마다 Info 로그를 남긴다.
    void Commit() noexcept;
    // 마지막 Commit의 값으로 되돌린다. 되돌린 값이 설정에서 왔으면 다음 ApplySettings가 그 설정을
    // 다시 읽는다(값이 그대로여도).
    void Revert() noexcept;

    // 언어를 따로 고른 그룹의 타입을 out 뒤에 더한다. 오류: 할당 실패.
    Result<void> AppendTypeCultures(Array<AssetTypeCulture>& out) const noexcept;

    // 에셋 언어로 쓸 수 있는 태그로 읽는다(빈 값이면 빈 태그). 오류: 태그 문법 InvalidArgument,
    // 표에 없는 언어 Unsupported, 너무 긴 태그 CapacityExceeded. pseudo 언어는 받는다(원본을 쓴다).
    static Result<CultureTag> ParseCulture(StringView culture) noexcept;

private:
    struct Group {
        explicit Group(Allocator& allocator) noexcept
            : name(allocator), types(allocator), setting(allocator) {
        }

        String name;
        Array<TypeId> types;
        // 마지막으로 본 설정 값이다(settingSeen이 거짓이면 아직 보지 않았거나 다시 읽어야 한다).
        String setting;
        bool settingSeen = false;
        // Commit 전의 culture가 설정에서 왔는지다(Revert가 그 설정을 다시 읽게 한다).
        bool cultureFromSetting = false;
        CultureTag culture;
        CultureTag committed;
    };

    Result<void> ReadGroups(const AssetCultureGroupSettings& settings,
                            TypeRegistry& types) noexcept;
    Result<void> ReadGroupTypes(const AssetCultureGroup& source, TypeRegistry& types,
                                Group& group) const noexcept;
    // cultures를 읽는다. applies가 거짓이면 값을 기억만 한다.
    Result<void> ReadCultures(const AssetCultureGroupSettings& settings, bool applies) noexcept;

    Allocator* allocator_ = nullptr;
    Array<Group> groups_;
};

} // namespace engine_assets_detail

} // namespace rocks
