#pragma once

// Owner-only, protected Win32 ACL for files and directories. Keep this object alive through the create call.
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstddef>
#include <vector>

namespace hailstone::platform::detail {

struct UserSecurity {
    std::vector<std::byte> token_info;
    std::vector<std::byte> acl_storage;
    SECURITY_DESCRIPTOR descriptor{};
    SECURITY_ATTRIBUTES attributes{};

    PSID sid() const { return reinterpret_cast<const TOKEN_USER*>(token_info.data())->User.Sid; }
    bool initialize() {
        HANDLE token = nullptr;
        if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
        DWORD size = 0;
        ::GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        if (size == 0) {
            ::CloseHandle(token);
            return false;
        }
        token_info.resize(size);
        const bool got = ::GetTokenInformation(token, TokenUser, token_info.data(), size, &size) != 0;
        ::CloseHandle(token);
        if (!got || !::IsValidSid(sid())) return false;
        const DWORD acl_size = static_cast<DWORD>(sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD)) +
                               ::GetLengthSid(sid());
        acl_storage.resize(acl_size);
        auto* acl = reinterpret_cast<ACL*>(acl_storage.data());
        if (!::InitializeAcl(acl, acl_size, ACL_REVISION) ||
            !::AddAccessAllowedAceEx(acl, ACL_REVISION, CONTAINER_INHERIT_ACE | OBJECT_INHERIT_ACE,
                                     FILE_ALL_ACCESS, sid()) ||
            !::InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) ||
            !::SetSecurityDescriptorOwner(&descriptor, sid(), FALSE) ||
            !::SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE) ||
            !::SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED)) return false;
        attributes = {sizeof(SECURITY_ATTRIBUTES), &descriptor, FALSE};
        return true;
    }
};

} // namespace hailstone::platform::detail
#endif
