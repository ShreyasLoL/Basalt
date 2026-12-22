#include "basalt/economy/private_storage.hpp"
#include <cstdlib>
#include <cerrno>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace basalt::economy {
namespace {
using Result = common::Result<std::filesystem::path>;
Result failure() { return Result::failure({"PRIVATE_STORAGE_UNAVAILABLE", "Sandbox private storage could not be verified"}); }
}
Result private_world_directory(const std::filesystem::path& parent) {
    if (!parent.is_absolute()) return failure();
    std::error_code ec;
    if (!std::filesystem::is_directory(parent, ec) || ec) return failure();
    const auto child = parent / "BasaltGenesis";
#ifdef _WIN32
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return failure();
    DWORD size = 0;
    (void)GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    const auto word_count = (size + sizeof(std::uint64_t) - 1) / sizeof(std::uint64_t);
    std::vector<std::uint64_t> buffer(word_count);
    if (!size || !GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) { CloseHandle(token); return failure(); }
    CloseHandle(token);
    const auto user = reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid;
    LPWSTR sid = nullptr;
    if (!ConvertSidToStringSidW(user, &sid)) return failure();
    const std::wstring sddl = std::wstring(L"O:") + sid + L"D:P(A;OICI;FA;;;" + sid + L")";
    LocalFree(sid);
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) return failure();
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    const BOOL created = CreateDirectoryW(child.c_str(), &attributes);
    const DWORD create_error = created ? ERROR_SUCCESS : GetLastError();
    LocalFree(descriptor);
    if (!created && create_error != ERROR_ALREADY_EXISTS) return failure();
    HANDLE handle = CreateFileW(child.c_str(), READ_CONTROL | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return failure();
    FILE_ATTRIBUTE_TAG_INFO tag{};
    PSID owner = nullptr;
    PACL acl = nullptr;
    PSECURITY_DESCRIPTOR existing = nullptr;
    const bool attributes_ok = GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &tag, sizeof(tag)) &&
        (tag.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
    const DWORD security = GetSecurityInfo(handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                                          &owner, nullptr, &acl, nullptr, &existing);
    bool safe = attributes_ok && security == ERROR_SUCCESS && owner && EqualSid(owner, user) && acl;
    SECURITY_DESCRIPTOR_CONTROL control{}; DWORD revision = 0;
    safe = safe && GetSecurityDescriptorControl(existing, &control, &revision) && (control & SE_DACL_PROTECTED);
    ACL_SIZE_INFORMATION info{};
    safe = safe && GetAclInformation(acl, &info, sizeof(info), AclSizeInformation) && info.AceCount == 1;
    void* raw = nullptr;
    safe = safe && GetAce(acl, 0, &raw);
    if (safe) {
        const auto ace = static_cast<ACCESS_ALLOWED_ACE*>(raw);
        safe = ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE &&
               ace->Header.AceFlags == (OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE) &&
               EqualSid(&ace->SidStart, user) && ace->Mask == FILE_ALL_ACCESS;
    }
    if (existing) LocalFree(existing);
    CloseHandle(handle);
    if (!safe) return failure();
#else
    if (::mkdir(child.c_str(), 0700) != 0 && errno != EEXIST) return failure();
    struct stat info{};
    if (::lstat(child.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) || info.st_uid != ::geteuid() ||
        (info.st_mode & 07777) != 0700) return failure();
#endif
    return Result::success(child);
}
Result default_world_directory() {
#ifdef _WIN32
    wchar_t* value = nullptr; size_t size = 0;
    if (_wdupenv_s(&value, &size, L"LOCALAPPDATA") != 0 || !value) return failure();
    std::filesystem::path parent(value);
    std::free(value);
#else
    const char* value = std::getenv("HOME");
    if (!value || !*value) return failure();
    std::filesystem::path parent(value);
#endif
    return private_world_directory(parent);
}
}
