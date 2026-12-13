/*
 *  Copyright 2019-2023 Diligent Graphics LLC
 *  Copyright 2015-2019 Egor Yusov
 *
 *  Licensed under the Apache License, Version 2.0 (the "License");
 *  you may not use this file except in compliance with the License.
 *  You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 *  Unless required by applicable law or agreed to in writing, software
 *  distributed under the License is distributed on an "AS IS" BASIS,
 *  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *  See the License for the specific language governing permissions and
 *  limitations under the License.
 *
 *  In no event and under no legal theory, whether in tort (including negligence),
 *  contract, or otherwise, unless required by applicable law (such as deliberate
 *  and grossly negligent acts) or agreed to in writing, shall any Contributor be
 *  liable for any damages, including any direct, indirect, special, incidental,
 *  or consequential damages of any character arising as a result of this License or
 *  out of the use or inability to use the software (including but not limited to damages
 *  for loss of goodwill, work stoppage, computer failure or malfunction, or any and
 *  all other commercial damages or losses), even if such Contributor has been advised
 *  of the possibility of such damages.
 */

#pragma once

#include "../interface/Win32FileSystem.hpp"
#include "DebugUtilities.hpp"
#include <cerrno>
#include <climits>
#include <string_view>
#include <Windows.h>
#include <Shlwapi.h>

namespace Diligent
{

inline std::wstring Utf8ToWide(std::string_view Text)
{
    if (Text.empty() || Text.size() > INT_MAX)
        return {};

    const int Length = static_cast<int>(Text.size());
    const int Count  = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Text.data(), Length, nullptr, 0);
    if (Count == 0)
        return {};
    std::wstring Result(Count, L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Text.data(), Length, Result.data(), Count) == 0)
        return {};
    return Result;
}

inline std::string WideToUtf8(std::wstring_view Text)
{
    if (Text.empty() || Text.size() > INT_MAX)
        return {};

    const int Length = static_cast<int>(Text.size());
    const int Count  = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Text.data(), Length, nullptr, 0, nullptr, nullptr);
    if (Count == 0)
        return {};
    std::string Result(Count, '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Text.data(), Length, Result.data(), Count, nullptr, nullptr) == 0)
        return {};
    return Result;
}

class WindowsPathHelper
{
public:
    explicit WindowsPathHelper(const char* Path)
    {
        if (Path[0] == '\0')
            return;

        // NOTE: the MAX_PATH limitation apparently applies to the total path length.
        //       For a relative path, it also counts the implicit current directory part.
        //       As there is no reliable way to check if we will exceed the limit,
        //       always use the long path method.

        if (!WindowsFileSystem::IsPathAbsolute(Path))
        {
            m_Path = GetCurrentDirectory_();
            m_Path.push_back(WindowsFileSystem::SlashSymbol);
        }
        m_Path += Path;
        m_Path = WindowsFileSystem::SimplifyPath(m_Path.c_str());

        m_LongPathW = Utf8ToWide(m_Path);
        if (m_LongPathW.empty())
            return;

        constexpr const wchar_t* LongPathPrefix = LR"(\\?\)";
        if (m_LongPathW.compare(0, 4, LongPathPrefix) == 0)
            return;
        if (m_LongPathW.compare(0, 2, LR"(\\)") == 0)
            m_LongPathW.replace(0, 2, LR"(\\?\UNC\)");
        else
            m_LongPathW.insert(0, LongPathPrefix);
    }

    explicit WindowsPathHelper(const std::string& Path) :
        WindowsPathHelper{Path.c_str()}
    {}

#define CALL_WIN_FUNC(WinFunc, ...) (WinFunc##W(m_LongPathW.c_str(), ##__VA_ARGS__))

    bool PathFileExists_() const
    {
        return CALL_WIN_FUNC(PathFileExists) != FALSE;
    }

    DWORD GetFileAttributes_() const
    {
        return CALL_WIN_FUNC(GetFileAttributes);
    }

    bool SetFileAttributes_(DWORD dwAttributes) const
    {
        return CALL_WIN_FUNC(SetFileAttributes, dwAttributes) != FALSE;
    }

    bool CreateDirectory_() const
    {
        return CALL_WIN_FUNC(CreateDirectory, NULL) != FALSE;
    }

    bool DeleteFile_() const
    {
        return CALL_WIN_FUNC(DeleteFile) != FALSE;
    }

    bool RemoveDirectory_() const
    {
        return CALL_WIN_FUNC(RemoveDirectory) != FALSE;
    }
#undef CALL_WIN_FUNC

    static std::string GetCurrentDirectory_()
    {
        const DWORD Capacity = GetCurrentDirectoryW(0, nullptr);
        if (Capacity == 0)
            return {};

        std::wstring Path(Capacity, L'\0');
        const DWORD  Length = GetCurrentDirectoryW(Capacity, Path.data());
        if (Length == 0 || Length >= Capacity)
            return {};
        Path.resize(Length);
        return WideToUtf8(Path);
    }

    static bool SetWorkingDirectory(const char* Path)
    {
        BasicFileSystem::SetWorkingDirectory(Path);
        const std::wstring WidePath = Utf8ToWide(Path);
        return !WidePath.empty() && SetCurrentDirectoryW(WidePath.c_str()) != FALSE;
    }

    errno_t fopen(FILE** ppFile, const char* Mode) const
    {
        if (m_LongPathW.empty())
            return EINVAL;
        return _wfopen_s(ppFile, m_LongPathW.c_str(), Utf8ToWide(Mode).c_str());
    }

    std::string operator/(const char* Path) const
    {
        const Char WndSlash = WindowsFileSystem::SlashSymbol;

        std::string Res = m_Path;
        if (!Res.empty() && Res.back() != WndSlash)
            Res.push_back(WndSlash);
        Res.append(Path);

        return Res;
    }

    std::wstring operator/(const wchar_t* Path) const
    {
        std::wstring Res = m_LongPathW;
        if (Res.empty())
            return {};
        if (Res.back() != L'\\')
            Res.push_back(L'\\');
        Res.append(Path);

        return Res;
    }

    std::string operator/(const std::string& Path) const
    {
        return *this / Path.c_str();
    }
    std::wstring operator/(const std::wstring& Path) const
    {
        return *this / Path.c_str();
    }

private:
    std::string  m_Path;
    std::wstring m_LongPathW;
};

} // namespace Diligent
