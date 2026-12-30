#pragma once

#include <Base/Types.h>
#include <EditorBackend/Documents/PackageDirtyTracker.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

// 기록부 dirty 시험용 패키지 추적기다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.3절·19.10절
// ST4e1). 객체마다 패키지를 정해 두고 dirty·저장 수를 메모리에 둔다. 할당하지 않는다(고정 표).
namespace rocks::editor::package_tracker_test {

// 시험 패키지 id다(low가 같으면 같은 패키지).
inline AssetId TestPackageId(uint64 low) noexcept {
    return AssetId{Guid{0x7e57da7a00000000ull, low}};
}

class TestPackageTracker final : public PackageDirtyTracker {
public:
    static constexpr usize MaxObjects = 64;
    static constexpr usize MaxPackages = 8;

    // 패키지를 연다(깨끗, 저장 수 0 — unsaved면 늘 dirty). 표가 차면 거짓이다.
    bool Open(AssetId package, bool unsaved = false) noexcept {
        if (packageCount_ == MaxPackages) {
            return false;
        }

        packages_[packageCount_++] = Entry{package, PackageDirtyState{unsaved, unsaved, 0}, true};
        return true;
    }

    // object를 package에 둔다(이미 다른 패키지에 있으면 옮긴다). 표가 차면 거짓이다.
    bool Assign(ObjectHandle object, AssetId package) noexcept {
        for (usize index = 0; index < objectCount_; ++index) {
            if (objects_[index].object == object) {
                objects_[index].package = package;
                return true;
            }
        }

        if (objectCount_ == MaxObjects) {
            return false;
        }

        objects_[objectCount_++] = Member{object, package};
        return true;
    }

    // 저장을 흉내 낸다(저장 수를 올리고 깨끗하게 — EditorPackageSet::Save).
    void Save(AssetId package) noexcept {
        if (Entry* entry = Find(package)) {
            ++entry->state.saves;
            entry->state.dirty = false;
            entry->state.unsaved = false;
        }
    }

    // 고칠 수 없는 패키지로 둔다(읽기 전용 파일이나 plugin).
    void SetReadOnly(AssetId package, bool readOnly) noexcept {
        if (Entry* entry = Find(package)) {
            entry->state.readOnly = readOnly;
        }
    }

    // 닫는다(State가 거짓, SetDirty는 무시).
    void Close(AssetId package) noexcept {
        if (Entry* entry = Find(package)) {
            entry->open = false;
        }
    }

    bool Dirty(AssetId package) const noexcept {
        const Entry* entry = Find(package);
        return entry != nullptr && entry->state.dirty;
    }

    bool PackageOf(ObjectHandle object, AssetId& package) const noexcept override {
        ++packageOfCalls;
        if (onPackageOf != nullptr) {
            onPackageOf(user);
        }

        for (usize index = 0; index < objectCount_; ++index) {
            if (objects_[index].object == object) {
                package = objects_[index].package;
                return true;
            }
        }

        return false;
    }

    bool State(AssetId package, PackageDirtyState& state) const noexcept override {
        const Entry* entry = Find(package);
        if (entry == nullptr) {
            return false;
        }

        state = entry->state;
        return true;
    }

    void SetDirty(AssetId package, bool dirty) noexcept override {
        ++setDirtyCalls;
        if (onSetDirty != nullptr) {
            onSetDirty(user);
        }

        if (Entry* entry = Find(package)) {
            entry->state.dirty = dirty || entry->state.unsaved;
        }
    }

    // 콜백 수와 콜백 안에서 부를 시험 함수다(재진입 시험).
    mutable uint32 packageOfCalls = 0;
    uint32 setDirtyCalls = 0;
    void (*onPackageOf)(void* user) noexcept = nullptr;
    void (*onSetDirty)(void* user) noexcept = nullptr;
    void* user = nullptr;

private:
    struct Member {
        ObjectHandle object;
        AssetId package;
    };

    struct Entry {
        AssetId package;
        PackageDirtyState state;
        bool open = false;
    };

    Entry* Find(AssetId package) noexcept {
        for (usize index = 0; index < packageCount_; ++index) {
            if (packages_[index].open && packages_[index].package == package) {
                return &packages_[index];
            }
        }

        return nullptr;
    }

    const Entry* Find(AssetId package) const noexcept {
        return const_cast<TestPackageTracker*>(this)->Find(package);
    }

    Member objects_[MaxObjects] = {};
    usize objectCount_ = 0;
    Entry packages_[MaxPackages] = {};
    usize packageCount_ = 0;
};

} // namespace rocks::editor::package_tracker_test
